// SPDX-License-Identifier: Apache-2.0
#include <drivers/button_control.h>

#include <tactility/device.h>
#include <tactility/driver.h>
#include <tactility/drivers/gpio.h>
#include <tactility/drivers/gpio_controller.h>
#include <tactility/drivers/keyboard.h>
#include <tactility/error.h>
#include <tactility/log.h>
#include <tactility/time.h>

#include <cstdlib>

#define TAG "ButtonControl"
#define GET_CONFIG(device) (static_cast<const ButtonControlConfig*>((device)->config))

// Four buttons may each queue a press/release pair before the caller drains the queue.
constexpr auto BUTTON_CONTROL_PENDING_CAPACITY = 16;

struct ButtonControlPendingEvent {
    uint32_t key;
    bool pressed;
};

struct ButtonControlButtonState {
    GpioDescriptor* descriptor;
    bool in_use;
    bool debounced_pressed;
    uint32_t press_start_time;
    uint32_t last_change_time;
    uint32_t short_press_key;
    uint32_t long_press_key;
    bool repeat_enabled;
    bool repeat_started;
    uint32_t next_repeat_time;
};

struct ButtonControlInternal {
    ButtonControlButtonState primary;
    ButtonControlButtonState secondary;
    ButtonControlButtonState up;
    ButtonControlButtonState down;
    ButtonControlButtonState left;
    ButtonControlButtonState right;
    ButtonControlButtonState enter;
    ButtonControlButtonState back;
    bool directional_mode;
    ButtonControlPendingEvent pending[BUTTON_CONTROL_PENDING_CAPACITY];
    uint8_t pending_head;
    uint8_t pending_count;
};

static void push_pending(ButtonControlInternal* internal, uint32_t key, bool pressed) {
    if (internal->pending_count >= BUTTON_CONTROL_PENDING_CAPACITY) {
        LOG_W(TAG, "Pending event queue full, dropping event");
        return;
    }
    uint8_t tail = (internal->pending_head + internal->pending_count) % BUTTON_CONTROL_PENDING_CAPACITY;
    internal->pending[tail] = { .key = key, .pressed = pressed };
    internal->pending_count++;
}

static bool pop_pending(ButtonControlInternal* internal, ButtonControlPendingEvent* out_event) {
    if (internal->pending_count == 0) {
        return false;
    }
    *out_event = internal->pending[internal->pending_head];
    internal->pending_head = (internal->pending_head + 1) % BUTTON_CONTROL_PENDING_CAPACITY;
    internal->pending_count--;
    return true;
}

// region Driver lifecycle

static error_t acquire_button(const GpioPinSpec& pin, uint32_t short_press_key, uint32_t long_press_key, bool repeat_enabled, ButtonControlButtonState* out_state) {
    if (pin.gpio_controller == nullptr) {
        *out_state = {};
        return ERROR_NONE;
    }

    auto* descriptor = gpio_descriptor_acquire(pin.gpio_controller, pin.pin, pin.flags | GPIO_FLAG_DIRECTION_INPUT, GPIO_OWNER_GPIO);
    if (descriptor == nullptr) {
        LOG_E(TAG, "Failed to acquire GPIO descriptor");
        return ERROR_RESOURCE;
    }

    *out_state = {
        .descriptor = descriptor,
        .in_use = true,
        .debounced_pressed = false,
        .press_start_time = 0,
        .last_change_time = 0,
        .short_press_key = short_press_key,
        .long_press_key = long_press_key,
        .repeat_enabled = repeat_enabled,
        .repeat_started = false,
        .next_repeat_time = 0,
    };
    return ERROR_NONE;
}

static void release_button(ButtonControlButtonState* state) {
    if (state->in_use) {
        gpio_descriptor_release(state->descriptor);
        *state = {};
    }
}

static void release_all_buttons(ButtonControlInternal* internal) {
    release_button(&internal->primary);
    release_button(&internal->secondary);
    release_button(&internal->up);
    release_button(&internal->down);
    release_button(&internal->left);
    release_button(&internal->right);
    release_button(&internal->enter);
    release_button(&internal->back);
}

static error_t start(Device* device) {
    const auto* config = GET_CONFIG(device);

    auto* internal = static_cast<ButtonControlInternal*>(malloc(sizeof(ButtonControlInternal)));
    if (internal == nullptr) {
        return ERROR_OUT_OF_MEMORY;
    }
    *internal = {};

    const bool has_up = config->pin_up.gpio_controller != nullptr;
    const bool has_down = config->pin_down.gpio_controller != nullptr;
    const bool has_left = config->pin_left.gpio_controller != nullptr;
    const bool has_right = config->pin_right.gpio_controller != nullptr;
    const bool has_enter = config->pin_enter.gpio_controller != nullptr;
    const bool has_back = config->pin_back.gpio_controller != nullptr;
    const bool any_directional_pin = has_up || has_down || has_left || has_right || has_enter || has_back;

    error_t error = ERROR_NONE;
    if (any_directional_pin) {
        if (!(has_up && has_down && has_left && has_right && has_enter && has_back)) {
            LOG_E(TAG, "Six-button mode requires UP, DOWN, LEFT, RIGHT, ENTER and BACK pins");
            free(internal);
            return ERROR_RESOURCE;
        }

        internal->directional_mode = true;
        error = acquire_button(config->pin_up, CODEPOINT_ARROW_UP, CODEPOINT_ARROW_UP, true, &internal->up);
        if (error == ERROR_NONE) {
            error = acquire_button(config->pin_down, CODEPOINT_ARROW_DOWN, CODEPOINT_ARROW_DOWN, true, &internal->down);
        }
        if (error == ERROR_NONE) {
            error = acquire_button(config->pin_left, CODEPOINT_ARROW_LEFT, CODEPOINT_ARROW_LEFT, true, &internal->left);
        }
        if (error == ERROR_NONE) {
            error = acquire_button(config->pin_right, CODEPOINT_ARROW_RIGHT, CODEPOINT_ARROW_RIGHT, true, &internal->right);
        }
        if (error == ERROR_NONE) {
            error = acquire_button(config->pin_enter, CODEPOINT_ENTER, CODEPOINT_ENTER, false, &internal->enter);
        }
        if (error == ERROR_NONE) {
            error = acquire_button(config->pin_back, CODEPOINT_ESCAPE, CODEPOINT_ESCAPE, false, &internal->back);
        }
    } else {
        if (config->pin_primary.gpio_controller == nullptr) {
            LOG_E(TAG, "No button pins configured");
            free(internal);
            return ERROR_RESOURCE;
        }

        const bool two_button_mode = config->pin_secondary.gpio_controller != nullptr;
        error = acquire_button(
            config->pin_primary,
            two_button_mode ? CODEPOINT_ENTER : CODEPOINT_FOCUS_NEXT,
            two_button_mode ? CODEPOINT_ESCAPE : CODEPOINT_ENTER,
            false,
            &internal->primary
        );
        if (error == ERROR_NONE) {
            error = acquire_button(
                config->pin_secondary,
                CODEPOINT_FOCUS_NEXT,
                CODEPOINT_FOCUS_PREVIOUS,
                false,
                &internal->secondary
            );
        }
    }

    if (error != ERROR_NONE) {
        release_all_buttons(internal);
        free(internal);
        return error;
    }

    device_set_driver_data(device, internal);
    return ERROR_NONE;
}

static error_t stop(Device* device) {
    auto* internal = static_cast<ButtonControlInternal*>(device_get_driver_data(device));
    if (internal != nullptr) {
        release_all_buttons(internal);
        free(internal);
        device_set_driver_data(device, nullptr);
    }
    return ERROR_NONE;
}

// endregion

// region KeyboardApi

// Long press is only distinguished from short press at release time, by how long the button
// was held - not at the moment it's first pressed. This matches physical button behavior:
// you can't know a press is "long" until it either ends or the threshold is reached.
static void poll_button(const ButtonControlConfig* config, ButtonControlInternal* internal, ButtonControlButtonState* state) {
    if (!state->in_use) {
        return;
    }

    bool high = false;
    if (gpio_descriptor_get_level(state->descriptor, &high) != ERROR_NONE) {
        return;
    }
    bool raw_pressed = config->active_low ? !high : high;

    uint32_t now = get_millis();
    if ((now - state->last_change_time) < config->debounce_ms) {
        return;
    }

    if (raw_pressed == state->debounced_pressed) {
        // Directional keys produce an immediate tap, then repeat after the configured
        // initial delay. A signed subtraction keeps the deadline safe across millis wrap.
        if (raw_pressed && state->repeat_started &&
            static_cast<int32_t>(now - state->next_repeat_time) >= 0) {
            push_pending(internal, state->short_press_key, true);
            push_pending(internal, state->short_press_key, false);
            state->next_repeat_time = now + config->repeat_interval_ms;
        }
        return;
    }
    state->last_change_time = now;
    state->debounced_pressed = raw_pressed;

    if (raw_pressed) {
        state->press_start_time = now;
        state->repeat_started = state->repeat_enabled &&
            config->repeat_delay_ms > 0 && config->repeat_interval_ms > 0;
        if (state->repeat_started) {
            // First movement happens immediately; only the subsequent movements wait.
            push_pending(internal, state->short_press_key, true);
            push_pending(internal, state->short_press_key, false);
            state->next_repeat_time = now + config->repeat_delay_ms;
        }
        return;
    }

    if (state->repeat_started) {
        state->repeat_started = false;
        return;
    }

    // Non-repeating buttons retain the original short/long press behaviour.
    uint32_t held_ms = now - state->press_start_time;
    uint32_t key = held_ms < config->long_press_ms ? state->short_press_key : state->long_press_key;
    push_pending(internal, key, true);
    push_pending(internal, key, false);
}

static error_t button_control_read_key(Device* device, KeyboardKeyData* data) {
    const auto* config = GET_CONFIG(device);
    auto* internal = static_cast<ButtonControlInternal*>(device_get_driver_data(device));

    if (internal->directional_mode) {
        poll_button(config, internal, &internal->up);
        poll_button(config, internal, &internal->down);
        poll_button(config, internal, &internal->left);
        poll_button(config, internal, &internal->right);
        poll_button(config, internal, &internal->enter);
        poll_button(config, internal, &internal->back);
    } else {
        poll_button(config, internal, &internal->primary);
        poll_button(config, internal, &internal->secondary);
    }

    ButtonControlPendingEvent event;
    if (pop_pending(internal, &event)) {
        data->key = event.key;
        data->pressed = event.pressed;
        data->continue_reading = internal->pending_count > 0;
    } else {
        data->key = 0;
        data->pressed = false;
        data->continue_reading = false;
    }
    return ERROR_NONE;
}

// endregion

static constexpr KeyboardApi button_control_api = {
    .capabilities = KEYBOARD_CAPABILITY_RESTRICTED,
    .read_key = button_control_read_key,
    .get_backlight = nullptr,
};

Driver button_control_driver = {
    .name = "button_control",
    .compatible = (const char*[]) { "tactility,button-control", nullptr },
    .start_device = start,
    .stop_device = stop,
    .probe = nullptr,
    .api = &button_control_api,
    .device_type = &KEYBOARD_TYPE,
    .internal = nullptr
};
