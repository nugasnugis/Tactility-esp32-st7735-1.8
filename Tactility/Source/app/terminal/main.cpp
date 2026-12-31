#define L10N_APP "terminal"
#include <Tactility/i18n/AppDomain.h>
#include "tactility/memory.h"


#include <Tactility/app/terminal/Terminal.h>
#include <Tactility/app/terminal/TerminalRendererGeneric.h>
#include <Tactility/app/terminal/TerminalRendererLvgl.h>
#include <Tactility/app/terminal/TerminalRendererPpa.h>
#include <Tactility/app/terminalsettings/TerminalSettings.h>

#include <tactility/log.h>

#include <app/manager.h>
#include <app/manifest.h>
#include <app/scheduler.h>

#include <tactility/device.h>
#include <tactility/drivers/display.h>
#include <tactility/module.h>
#include <lvgl/fonts.h>
#include <lvgl/lvgl.h>
#include <lvgl/devices/keyboard.h>
#include <lvgl/module.h>
#include <lvgl_window_manager/system_bars.h>
#include <lvgl_window_manager/window_manager.h>

#include <cstring>

#include <tactility/drivers/keyboard.h>
#include <tactility/freertos/queue.h>

constexpr auto* TAG = "terminal";

namespace tt::app::terminal {

namespace {

constexpr UBaseType_t KEY_QUEUE_LENGTH = 16;

/** The keys that the keyboards of some devices don't have. Ctrl and Alt apply to the next key. */
const char* const TERMINAL_KEYS_MAP[] = {
    "Esc", "Tab", "Ctrl", "Alt", "|", "~", LV_SYMBOL_LEFT, LV_SYMBOL_UP, LV_SYMBOL_DOWN, LV_SYMBOL_RIGHT, ""
};
constexpr uint32_t CTRL_BUTTON = 2;
constexpr uint32_t ALT_BUTTON = 3;

struct WindowContext;

/** Builds the widgets of the window, whenever it's shown */
class WindowRenderer final : public TerminalRendererLvgl {
    WindowContext* context;
public:
    explicit WindowRenderer(WindowContext* context) : context(context) {}
    void prepare() override;
};

struct WindowContext {
    WindowRenderer renderer { this };
    AppInstanceId appInstanceId = 0;
    WindowId window = 0;
    TaskEventGroup eventGroup {};
    /** Signaled when the window is shown or hidden */
    uint32_t windowBit = 0;
    QueueHandle_t keys = nullptr;
    // Kept while the window is buried, so the keyboard is shown again when it resurfaces
    bool keyboardVisible = true;
    // Valid while the window is shown
    lv_obj_t* terminalKeys = nullptr;
    lv_obj_t* keyboard = nullptr;
    lv_obj_t* keyboardToggle = nullptr;
    lv_obj_t* keyboardToggleIcon = nullptr;
    lv_keyboard_mode_t keyboardMode = LV_KEYBOARD_MODE_TEXT_LOWER;
};

void showKeyboard(WindowContext* ctx, bool visible) {
    ctx->keyboardVisible = visible;
    lv_obj_set_hidden(ctx->terminalKeys, !visible);
    lv_obj_set_hidden(ctx->keyboard, !visible);
    if (ctx->keyboardToggleIcon != nullptr) {
        lv_label_set_text(ctx->keyboardToggleIcon, visible ? LV_SYMBOL_CLOSE : LV_SYMBOL_KEYBOARD);
    }
    if (visible && ctx->keyboard != nullptr) {
        lv_group_t* group = lv_obj_get_group(ctx->keyboard);
        if (group != nullptr) {
            lv_group_focus_obj(ctx->keyboard);
            // In editing mode LVGL maps UP/DOWN to the keyboard matrix instead
            // of moving focus away to the next widget.
            lv_group_set_editing(group, true);
        }
    } else if (ctx->keyboardToggle != nullptr) {
        lv_group_t* group = lv_obj_get_group(ctx->keyboardToggle);
        if (group != nullptr) {
            lv_group_set_editing(group, false);
            lv_group_focus_obj(ctx->keyboardToggle);
        }
    }
}

void onKeyboardToggled(lv_event_t* event) {
    auto* ctx = static_cast<WindowContext*>(lv_event_get_user_data(event));
    showKeyboard(ctx, !ctx->keyboardVisible);
}

/** The LVGL keypad read callback invokes this while holding the LVGL lock. */
bool onTerminalBack(void*) {
    terminal_request_stop();
    return true;
}

/** @return the key of the text of an on-screen key, or 0 when it isn't a key, e.g. one that changes the layout */
uint32_t getKey(const char* text) {
    struct Named {
        const char* text;
        uint32_t key;
    };
    static constexpr Named NAMED[] = {
        { "Esc", CODEPOINT_ESCAPE },
        { "Tab", CODEPOINT_TAB },
        { "Enter", CODEPOINT_ENTER },
        { LV_SYMBOL_NEW_LINE, CODEPOINT_ENTER },
        { LV_SYMBOL_OK, CODEPOINT_ENTER },
        { LV_SYMBOL_BACKSPACE, CODEPOINT_BACKSPACE },
        { LV_SYMBOL_LEFT, CODEPOINT_ARROW_LEFT },
        { LV_SYMBOL_RIGHT, CODEPOINT_ARROW_RIGHT },
        { LV_SYMBOL_UP, CODEPOINT_ARROW_UP },
        { LV_SYMBOL_DOWN, CODEPOINT_ARROW_DOWN },
    };
    for (const auto& named : NAMED) {
        if (strcmp(text, named.text) == 0) {
            return named.key;
        }
    }
    if (strlen(text) == 1 && text[0] >= 0x20 && text[0] < 0x7F) {
        return static_cast<uint8_t>(text[0]);
    }
    return 0;
}

/** Handles the keys of both the terminal keys and the keyboard */
void onKeyPressed(lv_event_t* event) {
    auto* ctx = static_cast<WindowContext*>(lv_event_get_user_data(event));
    auto* matrix = lv_event_get_current_target_obj(event);
    const uint32_t button = lv_buttonmatrix_get_selected_button(matrix);
    if (button == LV_BUTTONMATRIX_BUTTON_NONE) {
        return;
    }
    if (matrix == ctx->terminalKeys && (button == CTRL_BUTTON || button == ALT_BUTTON)) {
        return;
    }
    // The keyboard handles its layout keys first, and the selection then is a key of the new layout
    if (matrix == ctx->keyboard) {
        const lv_keyboard_mode_t mode = lv_keyboard_get_mode(matrix);
        if (mode != ctx->keyboardMode) {
            ctx->keyboardMode = mode;
            return;
        }
    }
    const char* text = lv_buttonmatrix_get_button_text(matrix, button);
    if (text == nullptr) {
        return;
    }
    if (strcmp(text, LV_SYMBOL_KEYBOARD) == 0 || strcmp(text, LV_SYMBOL_CLOSE) == 0) {
        showKeyboard(ctx, false);
        return;
    }
    const uint32_t key = getKey(text);
    if (key == 0) {
        return;
    }
    const TerminalKey terminalKey {
        .key = key,
        .ctrl = lv_buttonmatrix_has_button_ctrl(ctx->terminalKeys, CTRL_BUTTON, LV_BUTTONMATRIX_CTRL_CHECKED),
        .alt = lv_buttonmatrix_has_button_ctrl(ctx->terminalKeys, ALT_BUTTON, LV_BUTTONMATRIX_CTRL_CHECKED),
    };
    xQueueSend(ctx->keys, &terminalKey, 0);
    lv_buttonmatrix_clear_button_ctrl(ctx->terminalKeys, CTRL_BUTTON, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_buttonmatrix_clear_button_ctrl(ctx->terminalKeys, ALT_BUTTON, LV_BUTTONMATRIX_CTRL_CHECKED);
}

/** The keys are for touch. A hardware keyboard types into the terminal directly. */
void createKeyboard(lv_obj_t* root, WindowContext* ctx) {
    ctx->terminalKeys = lv_buttonmatrix_create(root);
    // Keep this row in the app's LVGL input group so the six NNOS buttons can
    // select terminal controls before navigating the virtual keyboard.
    lv_buttonmatrix_set_map(ctx->terminalKeys, TERMINAL_KEYS_MAP);
    lv_buttonmatrix_set_button_ctrl(ctx->terminalKeys, CTRL_BUTTON, LV_BUTTONMATRIX_CTRL_CHECKABLE);
    lv_buttonmatrix_set_button_ctrl(ctx->terminalKeys, ALT_BUTTON, LV_BUTTONMATRIX_CTRL_CHECKABLE);
    lv_obj_set_size(ctx->terminalKeys, LV_PCT(100), static_cast<int32_t>(lvgl_get_text_font_height(FONT_SIZE_DEFAULT)) + LV_DPX(16));
    lv_obj_add_event_cb(ctx->terminalKeys, onKeyPressed, LV_EVENT_VALUE_CHANGED, ctx);

    ctx->keyboard = lv_keyboard_create(root);
    lv_obj_set_size(ctx->keyboard, LV_PCT(100), LV_PCT(34));
    ctx->keyboardMode = lv_keyboard_get_mode(ctx->keyboard);
    lv_obj_add_event_cb(ctx->keyboard, onKeyPressed, LV_EVENT_VALUE_CHANGED, ctx);

    showKeyboard(ctx, ctx->keyboardVisible);
}

void onWindowDeleted(lv_event_t* event) {
    static_cast<WindowContext*>(lv_event_get_user_data(event))->renderer.attachCanvas(nullptr);
}

void createWidgets(lv_obj_t* root, WindowContext* ctx) {
    lv_obj_add_event_cb(root, onWindowDeleted, LV_EVENT_DELETE, ctx);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(root, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(root, 0, LV_STATE_DEFAULT);

    // A small floating toggle keeps the virtual keyboard accessible while the
    // system bars are hidden for a true full-panel terminal.
    ctx->keyboardToggle = lv_button_create(root);
    lv_obj_set_size(ctx->keyboardToggle, 22, 18);
    lv_obj_align(ctx->keyboardToggle, LV_ALIGN_TOP_RIGHT, -1, 1);
    lv_obj_set_floating(ctx->keyboardToggle, true);
    lv_obj_set_style_pad_all(ctx->keyboardToggle, 0, LV_STATE_DEFAULT);
    ctx->keyboardToggleIcon = lv_label_create(ctx->keyboardToggle);
    lv_obj_center(ctx->keyboardToggleIcon);
    lv_obj_add_event_cb(ctx->keyboardToggle, onKeyboardToggled, LV_EVENT_SHORT_CLICKED, ctx);

    auto* canvas = lv_canvas_create(root);
    lv_obj_set_width(canvas, LV_PCT(100));
    lv_obj_set_flex_grow(canvas, 1);
    lv_obj_set_clickable(canvas, true);
    // Dragging scrolls the terminal's history, not the window
    lv_obj_set_scroll_chain(canvas, false);

    ctx->renderer.attachCanvas(canvas);
    createKeyboard(root, ctx);
    showKeyboard(ctx, ctx->keyboardVisible);
    // The toggle is a floating control created before the canvas and keyboard;
    // explicitly raise it so it remains clickable above both.
    lv_obj_move_foreground(ctx->keyboardToggle);

    system_bars_set_main_action(nullptr, nullptr, nullptr);
    system_bars_set_page_buttons_visible(false);
}

void WindowRenderer::prepare() {
    uint32_t flags = 0;
    if (task_event_group_wait(&context->eventGroup, context->windowBit, false, &flags, 0) != ERROR_NONE) {
        return;
    }
    WindowContent content {};
    if (window_manager_begin(context->window, &content)) {
        // The terminal owns the full panel only while it is the topmost window.
        system_bars_set_statusbar_visible(false);
        if (content.is_new) {
            createWidgets(content.root, context);
        }
        window_manager_end(context->window);
    } else {
        // A window above Terminal needs the normal system strip back.
        lvgl_lock();
        system_bars_set_statusbar_visible(true);
        lvgl_unlock();
    }
}

bool hasArgument(int argc, char* argv[], const char* argument) {
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], argument) == 0) {
            return true;
        }
    }
    return false;
}

/** The first argument that isn't an option is a script to run, e.g. a file that was opened in the Files app */
const char* findScriptPath(int argc, char* argv[]) {
    for (int i = 0; i < argc; i++) {
        if (strncmp(argv[i], "--", 2) != 0) {
            return argv[i];
        }
    }
    return nullptr;
}

bool runInWindow(Device* display, const char* scriptPath) {
    WindowContext ctx;
    ctx.appInstanceId = app_scheduler_current_app_id();
    ctx.keys = xQueueCreate(KEY_QUEUE_LENGTH, sizeof(TerminalKey));
    if (ctx.keys == nullptr) {
        LOG_E(TAG, "Failed to create the key queue");
        return false;
    }

    task_event_group_construct(&ctx.eventGroup);
    EventSubscription* windowEvents = nullptr;
    bool started = false;
    if (window_manager_open(ctx.appInstanceId, &ctx.eventGroup, &ctx.window, &windowEvents) == ERROR_NONE) {
        ctx.windowBit = event_subscription_get_bit(windowEvents);
        // The custom terminal keyboard is not registered as LVGL's generic software
        // keyboard, so Escape/Back must explicitly request a clean shell shutdown.
        lvgl_lock();
        lvgl_keyboard_set_back_handler(onTerminalBack, &ctx);
        lvgl_unlock();
        // The renderer prepares its full-panel window and hides the status strip
        // only while that window is actually visible.
        ctx.renderer.prepare();
        started = runTerminal(display, ctx.renderer, false, scriptPath, terminalsettings::start, ctx.keys, true);
        lvgl_lock();
        lvgl_keyboard_set_back_handler(nullptr, nullptr);
        lvgl_unlock();
        window_manager_close(ctx.window);

        lvgl_lock();
        system_bars_set_statusbar_visible(true);
        lvgl_unlock();
    }
    task_event_group_destruct(&ctx.eventGroup);
    vQueueDelete(ctx.keys);
    return started;
}

void runFullscreen(Device* display, const char* scriptPath) {
    // Stop LVGL, because terminal has custom rendering
    auto lvgl_active = module_is_started(&lvgl_module);
    if (lvgl_active && module_stop(&lvgl_module) != ERROR_NONE) {
        LOG_E(TAG, "Failed to stop LVGL");
        return;
    }

    TerminalRendererPpa ppaRenderer;
    TerminalRendererGeneric genericRenderer;
    TerminalRenderer& renderer = TerminalRendererPpa::isSupported()
        ? static_cast<TerminalRenderer&>(ppaRenderer)
        : static_cast<TerminalRenderer&>(genericRenderer);
    runTerminal(display, renderer, true, scriptPath);

    // If needed, restart LVGL
    if (lvgl_active && !module_is_started(&lvgl_module)) {
        LOG_I(TAG, "Restarting LVGL");
        module_start(&lvgl_module);
    }
}

} // namespace

int main(int argc, char* argv[]) {
    Device* display_device = nullptr;
    if (device_get_first_active_by_type(&DISPLAY_TYPE, &display_device) != ERROR_NONE) {
        LOG_E(TAG, "No display device found");
        return 0;
    }

#ifdef ESP_PLATFORM
    const bool memory_sufficient = memory_external_total() > 0;
#else
    const bool memory_sufficient = true;
#endif

    // The LVGL terminal needs a contiguous RGB565 canvas. On no-PSRAM devices,
    // try it only when the current internal heap can hold the canvas and glyph data.
    // If renderer startup still fails, runInWindow() returns false and we fall back.
    constexpr size_t MIN_INTERNAL_FREE_FOR_LVGL_TERMINAL = 112 * 1024;
    constexpr size_t MIN_INTERNAL_BLOCK_FOR_LVGL_TERMINAL = 48 * 1024;
    const uint32_t displayPixels =
        static_cast<uint32_t>(display_get_resolution_x(display_device)) *
        static_cast<uint32_t>(display_get_resolution_y(display_device));
    const bool smallPanel = displayPixels <= 24000;
    const bool internalMemorySufficient =
        smallPanel &&
        memory_heap_free() >= MIN_INTERNAL_FREE_FOR_LVGL_TERMINAL &&
        memory_heap_largest_block() >= MIN_INTERNAL_BLOCK_FOR_LVGL_TERMINAL;
    const bool useLvgl = module_is_started(&lvgl_module) &&
        (memory_sufficient || internalMemorySufficient) &&
        !hasArgument(argc, argv, "--no-lvgl");

    const char* scriptPath = findScriptPath(argc, argv);
    bool startedInWindow = false;
    if (useLvgl) {
        startedInWindow = runInWindow(display_device, scriptPath);
        if (!startedInWindow) {
            LOG_W(TAG, "LVGL terminal did not start; falling back to fullscreen renderer");
        }
    }
    if (!startedInWindow) {
        runFullscreen(display_device, scriptPath);
    }

    device_put(display_device);

    return 0;
}

extern const ::AppManifest manifest = {
    .id = "tactility.terminal",
    .name = "Terminal",
    .category = APP_CATEGORY_SYSTEM,
    .location = { .type = APP_LOCATION_MEMORY, .location = reinterpret_cast<void*>(main) },
    .flags = 0,
    .stack = { .depth = 5120, .desired_memory_capability = MEMORY_CAPABILITY_EXTERNAL },
};

}
