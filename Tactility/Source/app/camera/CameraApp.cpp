// SPDX-License-Identifier: Apache-2.0
#ifdef ESP_PLATFORM

#include <nnos_camera/nnos_camera.h>

#include <app/event.h>
#include <app/manifest.h>
#include <app/scheduler.h>
#include <graphics/pixel_buffer.h>
#include <jpeg/jpeg.h>
#include <lvgl_window_manager/window_manager.h>
#include <lvgl/grid_navigation.h>
#include <lvgl/lvgl.h>
#include <src/misc/cache/instance/lv_image_cache.h>
#include <tactility/check.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

namespace tt::app::camera {

namespace {
constexpr int CAMERA_WIDTH = 160;
constexpr int CAMERA_HEIGHT = 120;
constexpr size_t JPEG_CAPACITY = 48 * 1024;

struct Context {
    AppInstanceId appInstanceId = 0;
    lv_obj_t* status = nullptr;
    lv_obj_t* image = nullptr;
    lv_draw_buf_t drawBuffer{};
    PixelBuffer* pixels = nullptr;
    bool drawBufferReady = false;
    std::atomic<bool> captureRequested{false};
    uint32_t photoIndex = 1;
    uint32_t frameCount = 0;
    uint32_t fpsSampleFrames = 0;
    uint32_t displayedFps = 0;
    int64_t fpsSampleStartedUs = 0;
};

bool decodeBlock(const JpegBlock* block, void* context) {
    auto* pixels = static_cast<PixelBuffer*>(context);
    if (pixels == nullptr || block == nullptr || block->pixels == nullptr) {
        return false;
    }
    const auto* source = static_cast<const uint8_t*>(block->pixels);
    for (int row = 0; row < block->height; ++row) {
        auto* destination = static_cast<uint8_t*>(pixel_buffer_get_row(pixels, block->y + row));
        if (destination == nullptr) {
            return false;
        }
        destination += static_cast<size_t>(block->x) * 2;
        memcpy(destination, source + static_cast<size_t>(row) * block->stride_bytes,
               static_cast<size_t>(block->width) * 2);
    }
    return true;
}

bool decodeFrame(Context& ctx, const uint8_t* jpeg, size_t jpegSize) {
    JpegInfo info{};
    if (jpeg_get_info(jpeg, jpegSize, &info) != ERROR_NONE ||
        info.progressive || info.width != CAMERA_WIDTH || info.height != CAMERA_HEIGHT) {
        return false;
    }
    const JpegDecodeConfig config{DISPLAY_COLOR_FORMAT_RGB565, JPEG_SCALE_1_1};
    return jpeg_decode_blocks(jpeg, jpegSize, &config, decodeBlock, ctx.pixels) == ERROR_NONE;
}

bool savePhoto(Context& ctx, const uint8_t* data, size_t size, char* savedPath, size_t savedPathSize) {
    if (mkdir("/sdcard/DCIM", 0775) != 0 && errno != EEXIST) {
        return false;
    }
    if (mkdir("/sdcard/DCIM/NNOS", 0775) != 0 && errno != EEXIST) {
        return false;
    }

    for (unsigned attempt = 0; attempt < 1000; ++attempt) {
        char path[96];
        const uint32_t index = ctx.photoIndex++;
        const int length = snprintf(path, sizeof(path), "/sdcard/DCIM/NNOS/NNOS_%06lu.jpg",
                                    static_cast<unsigned long>(index));
        if (length <= 0 || static_cast<size_t>(length) >= sizeof(path)) {
            return false;
        }
        struct stat info{};
        if (stat(path, &info) == 0) {
            continue;
        }
        FILE* file = fopen(path, "wb");
        if (file == nullptr) {
            return false;
        }
        const size_t written = fwrite(data, 1, size, file);
        const bool closed = fclose(file) == 0;
        if (written != size || !closed) {
            remove(path);
            return false;
        }
        if (savedPath != nullptr && savedPathSize > 0) {
            snprintf(savedPath, savedPathSize, "%s", path);
        }
        return true;
    }
    return false;
}

void onCapture(lv_event_t* event) {
    auto* ctx = static_cast<Context*>(lv_event_get_user_data(event));
    ctx->captureRequested = true;
}

void onBack(lv_event_t* event) {
    auto* ctx = static_cast<Context*>(lv_event_get_user_data(event));
    app_event_emit_close(ctx->appInstanceId);
}

void createWidgets(lv_obj_t* root, Context& ctx) {
    lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_all(root, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(root, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(root, lv_color_black(), LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, LV_STATE_DEFAULT);
    lv_obj_set_scrollable(root, false);

    ctx.image = lv_image_create(root);
    lv_obj_set_size(ctx.image, CAMERA_WIDTH, CAMERA_HEIGHT);
    lv_obj_center(ctx.image);

    ctx.status = lv_label_create(root);
    lv_label_set_text(ctx.status, "Connecting to camera...");
    lv_obj_align(ctx.status, LV_ALIGN_TOP_LEFT, 2, 1);
    lv_obj_set_style_text_color(ctx.status, lv_color_white(), LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ctx.status, lv_color_black(), LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(ctx.status, LV_OPA_70, LV_STATE_DEFAULT);

    auto* buttons = lv_obj_create(root);
    lv_obj_set_size(buttons, LV_SIZE_CONTENT, 24);
    lv_obj_align(buttons, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(buttons, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(buttons, 1, LV_STATE_DEFAULT);
    lv_obj_set_style_pad_column(buttons, 4, LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(buttons, lv_color_black(), LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(buttons, LV_OPA_70, LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(buttons, 0, LV_STATE_DEFAULT);

    auto* capture = lv_button_create(buttons);
    lv_obj_set_size(capture, 52, 20);
    lv_obj_add_event_cb(capture, onCapture, LV_EVENT_SHORT_CLICKED, &ctx);
    lv_label_set_text(lv_label_create(capture), "Shot");

    auto* back = lv_button_create(buttons);
    lv_obj_set_size(back, 52, 20);
    lv_obj_add_event_cb(back, onBack, LV_EVENT_SHORT_CLICKED, &ctx);
    lv_label_set_text(lv_label_create(back), "Back");

    lvgl_grid_navigation_add(buttons);
    lvgl_grid_navigation_focus_without_touch(buttons, capture);
}

int32_t appMain(int argc, char* argv[]) {
    Context ctx{};
    ctx.appInstanceId = app_scheduler_current_app_id();
    auto* jpeg = static_cast<uint8_t*>(malloc(JPEG_CAPACITY));
    ctx.pixels = pixel_buffer_create(DISPLAY_COLOR_FORMAT_RGB565, CAMERA_WIDTH, CAMERA_HEIGHT);
    if (jpeg == nullptr || ctx.pixels == nullptr) {
        free(jpeg);
        if (ctx.pixels != nullptr) pixel_buffer_free(ctx.pixels);
        return 1;
    }

    const size_t stride = pixel_buffer_get_stride_bytes(ctx.pixels);
    if (lv_draw_buf_init(&ctx.drawBuffer, CAMERA_WIDTH, CAMERA_HEIGHT, LV_COLOR_FORMAT_RGB565,
                         stride, pixel_buffer_get_data(ctx.pixels), stride * CAMERA_HEIGHT) != LV_RESULT_OK) {
        free(jpeg);
        pixel_buffer_free(ctx.pixels);
        return 1;
    }
    ctx.drawBufferReady = true;

    TaskEventGroup eventGroup{};
    task_event_group_construct(&eventGroup);
    AppEventSubscription subscription{};
    check(app_event_subscribe(&subscription, &eventGroup) == ERROR_NONE);

    WindowId window = 0;
    bool shouldClose = window_manager_open(ctx.appInstanceId, &eventGroup, &window, nullptr) != ERROR_NONE;
    bool cameraConnected = false;

    while (!shouldClose) {
        AppEvent event{};
        while (app_event_poll(&subscription, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                shouldClose = true;
                break;
            }
        }
        if (shouldClose) break;

        if (!cameraConnected) {
            cameraConnected = nnos_camera_spi_ping() == ERROR_NONE;
            WindowContent content{};
            if (window_manager_begin(window, &content)) {
                if (content.is_new) createWidgets(content.root, ctx);
                if (ctx.status != nullptr) {
                    lv_label_set_text(ctx.status, cameraConnected ? "Camera connected" : "No SPI camera");
                }
                window_manager_end(window);
            }
            if (!cameraConnected) {
                vTaskDelay(pdMS_TO_TICKS(500));
                continue;
            }
        }

        size_t jpegSize = 0;
        uint16_t width = 0;
        uint16_t height = 0;
        const error_t captureResult =
            nnos_camera_spi_capture_jpeg(jpeg, JPEG_CAPACITY, &jpegSize, &width, &height);

        bool saved = false;
        char savedPath[96]{};
        const bool saveRequested = ctx.captureRequested.exchange(false);

        WindowContent content{};
        const bool shown = window_manager_begin(window, &content);
        if (shown) {
            if (content.is_new) createWidgets(content.root, ctx);
            if (captureResult == ERROR_NONE && width == CAMERA_WIDTH && height == CAMERA_HEIGHT) {
                if (ctx.drawBufferReady) lv_image_cache_drop(&ctx.drawBuffer);
                if (decodeFrame(ctx, jpeg, jpegSize)) {
                    lv_image_set_src(ctx.image, &ctx.drawBuffer);
                    lv_obj_invalidate(ctx.image);
                    ++ctx.frameCount;
                    ++ctx.fpsSampleFrames;
                    const int64_t nowUs = esp_timer_get_time();
                    if (ctx.fpsSampleStartedUs == 0) ctx.fpsSampleStartedUs = nowUs;
                    if (nowUs - ctx.fpsSampleStartedUs >= 1000000) {
                        ctx.displayedFps = ctx.fpsSampleFrames;
                        ctx.fpsSampleFrames = 0;
                        ctx.fpsSampleStartedUs = nowUs;
                    }
                    lv_label_set_text_fmt(ctx.status, "Live %lu FPS | %lu frames",
                                          static_cast<unsigned long>(ctx.displayedFps),
                                          static_cast<unsigned long>(ctx.frameCount));
                } else {
                    lv_label_set_text(ctx.status, "JPEG decode failed");
                }
            } else {
                cameraConnected = false;
                lv_label_set_text(ctx.status, "Camera link lost");
            }
            window_manager_end(window);
        }

        // File I/O runs outside the window-manager/LVGL lock.
        if (saveRequested && captureResult == ERROR_NONE) {
            saved = savePhoto(ctx, jpeg, jpegSize, savedPath, sizeof(savedPath));
            WindowContent statusContent{};
            if (window_manager_begin(window, &statusContent)) {
                if (ctx.status != nullptr) {
                    lv_label_set_text(ctx.status, saved ? "Photo saved to /DCIM/NNOS" : "Photo save failed");
                }
                window_manager_end(window);
            }
        }

        if (captureResult != ERROR_NONE) {
            cameraConnected = false;
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    window_manager_close(window);
    check(app_event_unsubscribe(&subscription) == ERROR_NONE);
    task_event_group_destruct(&eventGroup);
    lv_image_cache_drop(&ctx.drawBuffer);
    pixel_buffer_free(ctx.pixels);
    free(jpeg);
    return 0;
}

} // namespace

extern const ::AppManifest manifest = {
    .id = "nnos.camera",
    .name = "Camera",
    .category = APP_CATEGORY_USER,
    .location = { APP_LOCATION_MEMORY, reinterpret_cast<void*>(appMain) },
    .flags = 0,
    .stack = { .depth = 12288, .desired_memory_capability = 0 },
};

} // namespace tt::app::camera

#endif // ESP_PLATFORM
