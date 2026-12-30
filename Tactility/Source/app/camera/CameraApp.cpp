// SPDX-License-Identifier: Apache-2.0
#ifdef NNOS_CAMERA_SUPPORTED

#include <nnos_camera/nnos_camera.h>

#include <app/event.h>
#include <app/manifest.h>
#include <app/scheduler.h>
#include <graphics/pixel_buffer.h>
#include <jpeg/jpeg.h>
#include <lvgl_window_manager/window_manager.h>
#include <lvgl_window_manager/system_bars.h>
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


class MjpegAviWriter {
    FILE* file_ = nullptr;
    FILE* index_ = nullptr;
    char indexPath_[96]{};
    char videoPath_[96]{};
    bool failed_ = false;
    long riffSizePosition_ = 0;
    long hdrlSizePosition_ = 0;
    long strlSizePosition_ = 0;
    long moviSizePosition_ = 0;
    long moviDataStart_ = 0;
    long avihMicrosecondsPosition_ = 0;
    long avihMaxBytesPosition_ = 0;
    long avihFramesPosition_ = 0;
    long avihBufferPosition_ = 0;
    long strhScalePosition_ = 0;
    long strhRatePosition_ = 0;
    long strhFramesPosition_ = 0;
    long strhBufferPosition_ = 0;
    uint32_t frameCount_ = 0;
    uint32_t maxFrameSize_ = 0;
    int64_t startedAtUs_ = 0;

    static bool writeFourCC(FILE* file, const char* value) {
        return fwrite(value, 1, 4, file) == 4;
    }
    static bool write16(FILE* file, uint16_t value) {
        const uint8_t bytes[2] = {static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 8)};
        return fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes);
    }
    static bool write32(FILE* file, uint32_t value) {
        const uint8_t bytes[4] = {
            static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 8),
            static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 24)
        };
        return fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes);
    }
    static bool patch32(FILE* file, long position, uint32_t value) {
        const long current = ftell(file);
        if (current < 0 || fseek(file, position, SEEK_SET) != 0 || !write32(file, value)) {
            return false;
        }
        return fseek(file, current, SEEK_SET) == 0;
    }
    bool closeAndRemoveIndex() {
        if (index_ != nullptr) {
            fclose(index_);
            index_ = nullptr;
        }
        if (indexPath_[0] != '\0') {
            remove(indexPath_);
            indexPath_[0] = '\0';
        }
        return true;
    }

public:
    bool isRecording() const { return file_ != nullptr; }

    bool start(uint32_t sequence) {
        if (isRecording()) return false;
        if (mkdir("/sdcard/DCIM", 0775) != 0 && errno != EEXIST) return false;
        if (mkdir("/sdcard/DCIM/NNOS", 0775) != 0 && errno != EEXIST) return false;

        char videoPath[96]{};
        bool foundPath = false;
        for (unsigned attempt = 0; attempt < 1000; ++attempt) {
            const uint32_t number = sequence + attempt;
            snprintf(videoPath, sizeof(videoPath), "/sdcard/DCIM/NNOS/NNOS_VIDEO_%06lu.avi",
                     static_cast<unsigned long>(number));
            struct stat info{};
            if (stat(videoPath, &info) != 0) {
                foundPath = true;
                break;
            }
        }
        if (!foundPath) return false;

        snprintf(indexPath_, sizeof(indexPath_), "/sdcard/DCIM/NNOS/.nnos-video-index.tmp");
        snprintf(videoPath_, sizeof(videoPath_), "%s", videoPath);
        failed_ = false;
        file_ = fopen(videoPath, "wb+");
        index_ = fopen(indexPath_, "wb+");
        if (file_ == nullptr || index_ == nullptr) {
            if (file_ != nullptr) fclose(file_);
            file_ = nullptr;
            closeAndRemoveIndex();
            remove(videoPath);
            return false;
        }

        bool ok = writeFourCC(file_, "RIFF");
        riffSizePosition_ = ftell(file_);
        ok = ok && write32(file_, 0) && writeFourCC(file_, "AVI ");

        ok = ok && writeFourCC(file_, "LIST");
        hdrlSizePosition_ = ftell(file_);
        ok = ok && write32(file_, 0) && writeFourCC(file_, "hdrl");

        ok = ok && writeFourCC(file_, "avih") && write32(file_, 56);
        avihMicrosecondsPosition_ = ftell(file_);
        ok = ok && write32(file_, 50000);
        avihMaxBytesPosition_ = ftell(file_);
        ok = ok && write32(file_, 0);
        ok = ok && write32(file_, 0) && write32(file_, 0x10);
        avihFramesPosition_ = ftell(file_);
        ok = ok && write32(file_, 0);
        ok = ok && write32(file_, 0) && write32(file_, 1);
        avihBufferPosition_ = ftell(file_);
        ok = ok && write32(file_, 0);
        ok = ok && write32(file_, CAMERA_WIDTH) && write32(file_, CAMERA_HEIGHT);
        for (int i = 0; i < 4; ++i) ok = ok && write32(file_, 0);

        ok = ok && writeFourCC(file_, "LIST");
        strlSizePosition_ = ftell(file_);
        ok = ok && write32(file_, 0) && writeFourCC(file_, "strl");

        ok = ok && writeFourCC(file_, "strh") && write32(file_, 56);
        ok = ok && writeFourCC(file_, "vids") && writeFourCC(file_, "MJPG");
        ok = ok && write32(file_, 0) && write16(file_, 0) && write16(file_, 0);
        ok = ok && write32(file_, 0);
        strhScalePosition_ = ftell(file_);
        ok = ok && write32(file_, 1000);
        strhRatePosition_ = ftell(file_);
        ok = ok && write32(file_, 20000);
        ok = ok && write32(file_, 0);
        strhFramesPosition_ = ftell(file_);
        ok = ok && write32(file_, 0);
        strhBufferPosition_ = ftell(file_);
        ok = ok && write32(file_, 0);
        ok = ok && write32(file_, 0xFFFFFFFF) && write32(file_, 0);
        ok = ok && write16(file_, 0) && write16(file_, 0);
        ok = ok && write16(file_, CAMERA_WIDTH) && write16(file_, CAMERA_HEIGHT);

        ok = ok && writeFourCC(file_, "strf") && write32(file_, 40);
        ok = ok && write32(file_, 40) && write32(file_, CAMERA_WIDTH) && write32(file_, CAMERA_HEIGHT);
        ok = ok && write16(file_, 1) && write16(file_, 24);
        ok = ok && writeFourCC(file_, "MJPG") && write32(file_, 0);
        ok = ok && write32(file_, 0) && write32(file_, 0) && write32(file_, 0) && write32(file_, 0);

        const long strlEnd = ftell(file_);
        ok = ok && strlEnd >= 0 && patch32(file_, strlSizePosition_, static_cast<uint32_t>(strlEnd - (strlSizePosition_ + 4)));
        const long hdrlEnd = ftell(file_);
        ok = ok && hdrlEnd >= 0 && patch32(file_, hdrlSizePosition_, static_cast<uint32_t>(hdrlEnd - (hdrlSizePosition_ + 4)));

        ok = ok && writeFourCC(file_, "LIST");
        moviSizePosition_ = ftell(file_);
        ok = ok && write32(file_, 0) && writeFourCC(file_, "movi");
        moviDataStart_ = ftell(file_);
        if (!ok || moviDataStart_ < 0) {
            failed_ = true;
            finish();
            return false;
        }

        frameCount_ = 0;
        maxFrameSize_ = 0;
        startedAtUs_ = esp_timer_get_time();
        return true;
    }

    bool append(const uint8_t* jpeg, size_t size) {
        if (!isRecording() || index_ == nullptr || jpeg == nullptr || size == 0 ||
            size > UINT32_MAX) return false;
        const long position = ftell(file_);
        if (position < 0) return false;
        const uint32_t offset = static_cast<uint32_t>(position - moviDataStart_);
        const uint32_t frameSize = static_cast<uint32_t>(size);

        if (!writeFourCC(file_, "00dc") || !write32(file_, frameSize) ||
            fwrite(jpeg, 1, size, file_) != size ||
            ((size & 1u) != 0 && fputc(0, file_) == EOF) ||
            !writeFourCC(index_, "00dc") || !write32(index_, 0x10) ||
            !write32(index_, offset) || !write32(index_, frameSize)) {
            failed_ = true;
            return false;
        }

        ++frameCount_;
        if (frameSize > maxFrameSize_) maxFrameSize_ = frameSize;
        return true;
    }

    bool finish() {
        if (!isRecording()) {
            closeAndRemoveIndex();
            return true;
        }
        if (failed_ || frameCount_ == 0) {
            fclose(file_);
            file_ = nullptr;
            closeAndRemoveIndex();
            if (videoPath_[0] != '\0') remove(videoPath_);
            videoPath_[0] = '\0';
            return false;
        }

        bool ok = true;
        const long moviEnd = ftell(file_);
        if (moviEnd < 0 || moviSizePosition_ <= 0) {
            ok = false;
        } else {
            ok = patch32(file_, moviSizePosition_,
                         static_cast<uint32_t>(moviEnd - (moviSizePosition_ + 4))) && ok;
        }

        if (ok && index_ != nullptr && frameCount_ > 0) {
            ok = writeFourCC(file_, "idx1") && write32(file_, frameCount_ * 16u) && ok;
            rewind(index_);
            uint8_t copyBuffer[512];
            size_t count = 0;
            while (ok && (count = fread(copyBuffer, 1, sizeof(copyBuffer), index_)) > 0) {
                ok = fwrite(copyBuffer, 1, count, file_) == count;
            }
            if (ferror(index_)) ok = false;
        }

        const long fileEnd = ftell(file_);
        if (fileEnd < 0) ok = false;
        if (ok) {
            const int64_t elapsed = esp_timer_get_time() - startedAtUs_;
            const uint32_t frameInterval = (frameCount_ > 0 && elapsed > 0)
                ? static_cast<uint32_t>(elapsed / frameCount_) : 50000u;
            uint64_t rate64 = (elapsed > 0 && frameCount_ > 0)
                ? (static_cast<uint64_t>(frameCount_) * 1000000000ULL) / static_cast<uint64_t>(elapsed)
                : 20000ULL;
            if (rate64 == 0) rate64 = 1;
            if (rate64 > UINT32_MAX) rate64 = UINT32_MAX;
            const uint32_t rate = static_cast<uint32_t>(rate64);
            const uint64_t maxBytes64 = (static_cast<uint64_t>(maxFrameSize_) * rate) / 1000ULL;
            const uint32_t maxBytes = maxBytes64 > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(maxBytes64);
            ok = patch32(file_, avihMicrosecondsPosition_, frameInterval) && ok;
            ok = patch32(file_, avihMaxBytesPosition_, maxBytes) && ok;
            ok = patch32(file_, avihFramesPosition_, frameCount_) && ok;
            ok = patch32(file_, avihBufferPosition_, maxFrameSize_) && ok;
            ok = patch32(file_, strhScalePosition_, 1000) && ok;
            ok = patch32(file_, strhRatePosition_, rate) && ok;
            ok = patch32(file_, strhFramesPosition_, frameCount_) && ok;
            ok = patch32(file_, strhBufferPosition_, maxFrameSize_) && ok;
            ok = patch32(file_, riffSizePosition_, static_cast<uint32_t>(fileEnd - 8)) && ok;
        }

        if (fflush(file_) != 0) ok = false;
        if (fclose(file_) != 0) ok = false;
        file_ = nullptr;
        closeAndRemoveIndex();
        if (!ok && videoPath_[0] != '\0') remove(videoPath_);
        videoPath_[0] = '\0';
        return ok;
    }
};

struct Context {
    AppInstanceId appInstanceId = 0;
    lv_obj_t* status = nullptr;
    lv_obj_t* image = nullptr;
    lv_draw_buf_t drawBuffer{};
    PixelBuffer* pixels = nullptr;
    bool drawBufferReady = false;
    std::atomic<bool> captureRequested{false};
    std::atomic<bool> recordToggleRequested{false};
    MjpegAviWriter recorder;
    uint32_t photoIndex = 1;
    uint32_t videoIndex = 1;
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

bool initializeCameraBuffers(Context& ctx, uint8_t*& jpeg) {
    auto* candidateJpeg = static_cast<uint8_t*>(malloc(JPEG_CAPACITY));
    PixelBuffer* candidatePixels = pixel_buffer_create(DISPLAY_COLOR_FORMAT_RGB565, CAMERA_WIDTH, CAMERA_HEIGHT);
    if (candidateJpeg == nullptr || candidatePixels == nullptr) {
        free(candidateJpeg);
        if (candidatePixels != nullptr) pixel_buffer_free(candidatePixels);
        return false;
    }

    const size_t stride = pixel_buffer_get_stride_bytes(candidatePixels);
    if (lv_draw_buf_init(&ctx.drawBuffer, CAMERA_WIDTH, CAMERA_HEIGHT, LV_COLOR_FORMAT_RGB565,
                         stride, pixel_buffer_get_data(candidatePixels), stride * CAMERA_HEIGHT) != LV_RESULT_OK) {
        free(candidateJpeg);
        pixel_buffer_free(candidatePixels);
        ctx.drawBuffer = {};
        return false;
    }

    jpeg = candidateJpeg;
    ctx.pixels = candidatePixels;
    ctx.drawBufferReady = true;
    return true;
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

void onRecord(lv_event_t* event) {
    auto* ctx = static_cast<Context*>(lv_event_get_user_data(event));
    ctx->recordToggleRequested = true;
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
    lv_obj_set_size(capture, 44, 20);
    lv_obj_add_event_cb(capture, onCapture, LV_EVENT_CLICKED, &ctx);
    lv_label_set_text(lv_label_create(capture), "Shot");

    auto* record = lv_button_create(buttons);
    lv_obj_set_size(record, 44, 20);
    lv_obj_add_event_cb(record, onRecord, LV_EVENT_CLICKED, &ctx);
    lv_label_set_text(lv_label_create(record), "Rec");

    auto* back = lv_button_create(buttons);
    lv_obj_set_size(back, 44, 20);
    lv_obj_add_event_cb(back, onBack, LV_EVENT_CLICKED, &ctx);
    lv_label_set_text(lv_label_create(back), "Back");

    lvgl_grid_navigation_add(buttons);
    lvgl_grid_navigation_focus_without_touch(buttons, capture);
}

int32_t appMain(int argc, char* argv[]) {
    Context ctx{};
    ctx.appInstanceId = app_scheduler_current_app_id();
    // Do not reserve the camera's large JPEG and RGB buffers until the SPI peer
    // has answered. With the camera disconnected, the app must still open and
    // show a useful status on the 4 MB / no-PSRAM board.
    uint8_t* jpeg = nullptr;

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
                // Hide the status strip only while Camera is the visible top window.
                system_bars_set_statusbar_visible(false);
                if (content.is_new) createWidgets(content.root, ctx);
                if (ctx.status != nullptr) {
                    lv_label_set_text(ctx.status, cameraConnected ? "Camera connected" : "No SPI camera");
                }
                window_manager_end(window);
            } else {
                lvgl_lock();
                system_bars_set_statusbar_visible(true);
                lvgl_unlock();
            }
            if (!cameraConnected) {
                vTaskDelay(pdMS_TO_TICKS(500));
                continue;
            }
        }

        // Camera buffers are intentionally lazy: an unplugged camera consumes almost
        // no extra heap, and a low-memory allocation failure is shown instead of exiting.
        if (!ctx.drawBufferReady && !initializeCameraBuffers(ctx, jpeg)) {
            WindowContent content{};
            if (window_manager_begin(window, &content)) {
                system_bars_set_statusbar_visible(false);
                if (content.is_new) createWidgets(content.root, ctx);
                if (ctx.status != nullptr) {
                    lv_label_set_text(ctx.status, "Camera found; not enough RAM");
                }
                window_manager_end(window);
            } else {
                lvgl_lock();
                system_bars_set_statusbar_visible(true);
                lvgl_unlock();
            }
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        size_t jpegSize = 0;
        uint16_t width = 0;
        uint16_t height = 0;
        const error_t captureResult =
            nnos_camera_spi_capture_jpeg(jpeg, JPEG_CAPACITY, &jpegSize, &width, &height);

        bool recordError = false;
        bool recordStopped = false;
        if (ctx.recordToggleRequested.exchange(false)) {
            if (ctx.recorder.isRecording()) {
                recordError = !ctx.recorder.finish();
                recordStopped = !recordError;
            } else {
                recordError = !ctx.recorder.start(ctx.videoIndex++);
            }
        }

        bool saved = false;
        char savedPath[96]{};
        const bool saveRequested = ctx.captureRequested.exchange(false);

        WindowContent content{};
        const bool shown = window_manager_begin(window, &content);
        if (shown) {
            system_bars_set_statusbar_visible(false);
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
                    const int64_t sampleElapsedUs = nowUs - ctx.fpsSampleStartedUs;
                    if (sampleElapsedUs >= 1000000) {
                        ctx.displayedFps = static_cast<uint32_t>((static_cast<uint64_t>(ctx.fpsSampleFrames) * 1000000ULL) / static_cast<uint64_t>(sampleElapsedUs));
                        ctx.fpsSampleFrames = 0;
                        ctx.fpsSampleStartedUs = nowUs;
                    }
                    if (ctx.recorder.isRecording()) {
                        lv_label_set_text_fmt(ctx.status, "REC %lu | %lu FPS",
                                              static_cast<unsigned long>(ctx.frameCount),
                                              static_cast<unsigned long>(ctx.displayedFps));
                    } else {
                        lv_label_set_text_fmt(ctx.status, "Live %lu FPS | %lu frames",
                                              static_cast<unsigned long>(ctx.displayedFps),
                                              static_cast<unsigned long>(ctx.frameCount));
                    }
                } else {
                    lv_label_set_text(ctx.status, "JPEG decode failed");
                }
            } else {
                cameraConnected = false;
                lv_label_set_text(ctx.status, "Camera link lost");
            }
            window_manager_end(window);
        } else {
            lvgl_lock();
            system_bars_set_statusbar_visible(true);
            lvgl_unlock();
        }

        // File I/O runs outside the window-manager/LVGL lock, after the preview has been updated.
        if (captureResult == ERROR_NONE && ctx.recorder.isRecording()) {
            if (!ctx.recorder.append(jpeg, jpegSize)) {
                ctx.recorder.finish();
                recordError = true;
            }
        }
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

        if (recordError || recordStopped) {
            WindowContent statusContent{};
            if (window_manager_begin(window, &statusContent)) {
                if (ctx.status != nullptr) {
                    lv_label_set_text(ctx.status, recordError ? "Video recording failed" : "Video saved to /DCIM/NNOS");
                }
                window_manager_end(window);
            }
        }

        if (captureResult != ERROR_NONE) {
            if (ctx.recorder.isRecording()) ctx.recorder.finish();
            cameraConnected = false;
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    if (ctx.recorder.isRecording()) ctx.recorder.finish();
    window_manager_close(window);
    lvgl_lock();
    system_bars_set_statusbar_visible(true);
    lvgl_unlock();
    check(app_event_unsubscribe(&subscription) == ERROR_NONE);
    task_event_group_destruct(&eventGroup);
    if (ctx.drawBufferReady) {
        lvgl_lock();
        lv_image_cache_drop(&ctx.drawBuffer);
        lvgl_unlock();
    }
    if (ctx.pixels != nullptr) {
        pixel_buffer_free(ctx.pixels);
    }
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
    .stack = { .depth = 6144, .desired_memory_capability = 0 },
};

} // namespace tt::app::camera

#endif // NNOS_CAMERA_SUPPORTED
