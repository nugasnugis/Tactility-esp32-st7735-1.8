// SPDX-License-Identifier: Apache-2.0
#include <tactility/file_ops.h>

#include <tactility/concurrent/mutex.h>
#ifdef ESP_PLATFORM
#include <tactility/freertos/task.h>
#include <tactility/freertos/freertos.h>
#else
#include <tactility/concurrent/thread.h>
#include <tactility/delay.h>
#endif
#include <tactility/log.h>
#include <tactility/memory.h>
#include <tactility/time.h>

#include <atomic>
#include <cstring>
#include <new>

#define TAG "file_ops"

// Refcounted: one share for the subscriber, one for each queued item that references it.
// Lets file_ops_unsubscribe() sever the subscription at any time, also while work is still queued.
struct FileOpsLink {
    Mutex mutex;
    uint32_t owners = 1;
    bool subscribed = true;
    uint32_t completed = 0;

    FileOpsLink() { mutex_construct(&mutex); }
    ~FileOpsLink() { mutex_destruct(&mutex); }
};

namespace {

// Large enough for the file and settings helpers and for loading apps. It must be in internal RAM to access flash
constexpr size_t WORKER_STACK_SIZE = 5120;

struct Item {
    file_ops_work_fn_t work;
    void* context;
    FileOpsSubscription* subscription;
    FileOpsLink* link;
    Item* next;
    /** Copied from the subscription, which can be gone when the work runs */
    char tag[sizeof(FileOpsSubscription::internal.tag)];
};

// Small enough to stay in internal RAM, which is also where its mutex must be
struct State {
    Mutex mutex;
    Item* head = nullptr;
    Item* tail = nullptr;
    bool running = false;
#ifdef ESP_PLATFORM
    // One permanent worker avoids repeated internal-heap stack allocations and fragmentation.
    TaskHandle_t workerHandle = nullptr;
#else
    // The worker that has ended or is ending, as it can't free itself
    Thread* stale = nullptr;
#endif
    std::atomic<TaskHandle_t> workerTask { nullptr };

    State() { mutex_construct(&mutex); }
};

State& state() {
    static State instance;
    return instance;
}

const MemoryPolicy ITEM_POLICY = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 0 };

void release_link(FileOpsLink* link) {
    mutex_lock(&link->mutex);
    const bool last = (--link->owners == 0);
    mutex_unlock(&link->mutex);
    if (last) {
        delete link;
    }
}

void complete(Item* item) {
    FileOpsLink* link = item->link;
    if (link == nullptr) {
        return;
    }
    mutex_lock(&link->mutex);
    if (link->subscribed) {
        link->completed++;
        task_event_group_signal(item->subscription->internal.event_group, item->subscription->bit);
    }
    const bool last = (--link->owners == 0);
    mutex_unlock(&link->mutex);
    if (last) {
        delete link;
    }
}

Item* pop_next(State& s) {
    mutex_lock(&s.mutex);
    Item* item = s.head;
    if (item != nullptr) {
        s.head = item->next;
        if (s.head == nullptr) s.tail = nullptr;
    }
    mutex_unlock(&s.mutex);
    return item;
}

#ifdef ESP_PLATFORM
// Static storage is in internal DRAM, so the worker can start even when the heap is fragmented.
// ESP-IDF task stack depth is expressed in bytes.
static StaticTask_t workerTcb;
static StackType_t workerStack[WORKER_STACK_SIZE / sizeof(StackType_t)];

void worker_main(void* context) {
    auto& s = *static_cast<State*>(context);
    s.workerTask.store(xTaskGetCurrentTaskHandle());
    for (;;) {
        while (Item* item = pop_next(s)) {
            LOG_I(TAG, "Running %s", item->tag[0] != '\\0' ? item->tag : "untagged work");
            item->work(item->context);
            complete(item);
            memory_free(item);
        }
        // A task notification is retained if it arrives just before this wait.
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

bool start_worker(State& s) {
    if (s.workerHandle != nullptr) return true;
    s.workerHandle = xTaskCreateStatic(
        worker_main, "file_ops", WORKER_STACK_SIZE, &s,
        tskIDLE_PRIORITY + 1, workerStack, &workerTcb
    );
    if (s.workerHandle == nullptr) {
        LOG_E(TAG, "Static worker creation failed (stack=%u bytes, heap_free=%u, largest=%u)",
              (unsigned)WORKER_STACK_SIZE,
              (unsigned)memory_heap_free(),
              (unsigned)memory_heap_largest_block());
        return false;
    }
    s.running = true;
    return true;
}
#else
int32_t worker_main(void* context) {
    auto& s = *static_cast<State*>(context);
    s.workerTask.store(xTaskGetCurrentTaskHandle());
    while (Item* item = pop_next(s)) {
        LOG_I(TAG, "Running %s", item->tag[0] != '\\0' ? item->tag : "untagged work");
        item->work(item->context);
        complete(item);
        memory_free(item);
    }
    s.workerTask.store(nullptr);
    return 0;
}

bool start_worker(State& s) {
    if (s.stale != nullptr) {
        thread_join(s.stale, portMAX_DELAY, 1);
        thread_free(s.stale);
        s.stale = nullptr;
    }
    Thread* thread = thread_alloc_full("file_ops", WORKER_STACK_SIZE, worker_main, &s, -1);
    if (thread == nullptr || thread_start(thread) != ERROR_NONE) {
        if (thread != nullptr) thread_free(thread);
        return false;
    }
    s.stale = thread;
    s.running = true;
    return true;
}
#endif
}

extern "C" {

error_t file_ops_subscribe(FileOpsSubscription* sub, TaskEventGroup* event_group) {
    uint32_t bit;
    const error_t claim_result = task_event_group_claim_bit(event_group, &bit);
    if (claim_result != ERROR_NONE) {
        return claim_result;
    }

    auto* link = new (std::nothrow) FileOpsLink();
    if (link == nullptr) {
        task_event_group_release_bit(event_group, bit);
        return ERROR_OUT_OF_MEMORY;
    }

    sub->bit = bit;
    sub->internal.event_group = event_group;
    sub->internal.link = link;
    return ERROR_NONE;
}

void file_ops_tag(FileOpsSubscription* sub, const char* tag) {
    strncpy(sub->internal.tag, tag, sizeof(sub->internal.tag) - 1);
    sub->internal.tag[sizeof(sub->internal.tag) - 1] = '\0';
}

error_t file_ops_unsubscribe(FileOpsSubscription* sub) {
    FileOpsLink* link = sub->internal.link;
    if (link == nullptr) {
        return ERROR_NOT_FOUND;
    }
    // Caller-exclusive: the worker never reads this field
    sub->internal.link = nullptr;

    mutex_lock(&link->mutex);
    // The worker reads these under the same lock while subscribed is true
    TaskEventGroup* event_group = sub->internal.event_group;
    const uint32_t bit = sub->bit;
    sub->internal.event_group = nullptr;
    link->subscribed = false;
    const bool last = (--link->owners == 0);
    mutex_unlock(&link->mutex);

    // Nothing signals the bit anymore, as decided in the critical section above
    task_event_group_release_bit(event_group, bit);

    if (last) {
        delete link;
    }
    return ERROR_NONE;
}

error_t file_ops_queue(file_ops_work_fn_t work, void* context, FileOpsSubscription* sub) {
    FileOpsLink* link = nullptr;
    if (sub != nullptr) {
        link = sub->internal.link;
        if (link == nullptr) {
            return ERROR_INVALID_ARGUMENT;
        }
    }

    auto* item = static_cast<Item*>(memory_alloc_with_policy(sizeof(Item), &ITEM_POLICY));
    if (item == nullptr) {
        return ERROR_OUT_OF_MEMORY;
    }
    *item = { work, context, sub, link, nullptr, {} };
    if (sub != nullptr) {
        memcpy(item->tag, sub->internal.tag, sizeof(item->tag) - 1);
        item->tag[sizeof(item->tag) - 1] = '\0';
    }

    if (link != nullptr) {
        mutex_lock(&link->mutex);
        link->owners++;
        mutex_unlock(&link->mutex);
    }

    auto& s = state();
    mutex_lock(&s.mutex);
    if (s.tail != nullptr) {
        s.tail->next = item;
    } else {
        s.head = item;
    }
    s.tail = item;

    if (!s.running && !start_worker(s)) {
        // No worker exists yet, so this is the only queued item.
        s.head = nullptr;
        s.tail = nullptr;
        mutex_unlock(&s.mutex);
        LOG_E(TAG, "Failed to start the file operations task");
        if (link != nullptr) release_link(link);
        memory_free(item);
        return ERROR_RESOURCE;
    }
#ifdef ESP_PLATFORM
    TaskHandle_t worker = s.workerHandle;
#endif
    mutex_unlock(&s.mutex);
#ifdef ESP_PLATFORM
    xTaskNotifyGive(worker);
#endif
    return ERROR_NONE;
}

error_t file_ops_poll(FileOpsSubscription* sub) {
    FileOpsLink* link = sub->internal.link;
    if (link == nullptr) {
        return ERROR_TIMEOUT;
    }

    mutex_lock(&link->mutex);
    const bool available = link->completed > 0;
    if (available) {
        link->completed--;
    }
    mutex_unlock(&link->mutex);
    return available ? ERROR_NONE : ERROR_TIMEOUT;
}

bool file_ops_is_worker(void) {
    const TaskHandle_t current = xTaskGetCurrentTaskHandle();
    return current != nullptr && state().workerTask.load() == current;
}

error_t file_ops_run(file_ops_work_fn_t work, void* context) {
    if (file_ops_is_worker()) {
        work(context);
        return ERROR_NONE;
    }
    TaskEventGroup group {};
    task_event_group_construct(&group);
    if (group.internal.handle == nullptr || group.internal.bit_mutex.handle == nullptr) {
        if (group.internal.handle != nullptr) {
            event_group_destruct(&group.internal.handle);
        }
        if (group.internal.bit_mutex.handle != nullptr) {
            mutex_destruct(&group.internal.bit_mutex);
        }
        return ERROR_OUT_OF_MEMORY;
    }
    FileOpsSubscription subscription {};
    error_t error = file_ops_subscribe(&subscription, &group);
    if (error == ERROR_NONE) {
        error = file_ops_queue(work, context, &subscription);
        if (error == ERROR_NONE) {
            file_ops_await(&subscription, portMAX_DELAY);
        }
        file_ops_unsubscribe(&subscription);
    }
    task_event_group_destruct(&group);
    return error;
}

error_t file_ops_await(FileOpsSubscription* sub, TickType_t timeout) {
    if (file_ops_poll(sub) == ERROR_NONE) {
        return ERROR_NONE;
    }
    const TickType_t start = get_ticks();
    while (true) {
        const TickType_t elapsed = get_ticks() - start;
        if (elapsed >= timeout) {
            return ERROR_TIMEOUT;
        }
        if (task_event_group_wait(sub->internal.event_group, sub->bit, false, nullptr, timeout - elapsed) != ERROR_NONE) {
            return ERROR_TIMEOUT;
        }
        if (file_ops_poll(sub) == ERROR_NONE) {
            return ERROR_NONE;
        }
    }
}

}
