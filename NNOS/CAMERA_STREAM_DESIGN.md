# NNOS camera and single-card storage architecture

## Hardware topology

NNOS uses exactly one microSD card: the slot on the main ESP32/ST7735 board. The AI-Thinker ESP32-CAM is connected to the main board through a wired SPI link. The camera firmware does not use Wi-Fi or a local SD card.

```
OV2640 sensor
    |
AI-Thinker ESP32-CAM
    | SPI slave + READY
    | JPEG chunks
    v
Main classic ESP32 (SPI3 master)
    | JPEG block decoder
    v
ST7735 160x128 display
    |
    +---- JPEG still photos --> one microSD card
    |
    +---- future MJPEG/AVI writer --> same microSD card
```

Wi-Fi on the main ESP32 remains available for the App Center and online applications. It is independent of the camera transport.

## Live preview (not a recording)

- The Camera app repeatedly requests fresh OV2640 frames over SPI.
- The camera captures QQVGA (160×120) JPEG and holds one frame buffer until the main board releases it.
- The main board reads the JPEG in bounded chunks, validates packet sequence/frame IDs and CRC32, then releases the camera frame.
- The main board decodes JPEG in blocks of at most 16×16 pixels into an RGB565 buffer and updates the ST7735.
- Preview frames remain in RAM. They are not saved unless the user presses Shot or starts a future recording feature.
- The 160×120 frame is centered vertically on the 160×128 display, leaving four rows above and below.
- The Camera app measures displayed FPS. The target is 15–20 FPS, but this is not guaranteed until measured on the actual hardware. Recording may lower the achievable rate because the initial AVI writer is synchronous.

## Photo capture

1. User presses Shot in the built-in Camera app.
2. The app saves the next successfully received JPEG frame to `/sdcard/DCIM/NNOS/NNOS_XXXXXX.jpg`.
3. File creation and writing happen outside the LVGL lock.
4. The UI reports success only after the file has been written and closed.

The initial profile is QQVGA for preview and still capture. Higher still-image resolutions can be added after the cable path is stable.

## Video recording

Video recording now writes MJPEG-in-AVI on the main ESP32. The Camera app writes AVI headers, JPEG frame chunks, and the final index to the same microSD card.

The first implementation writes frames synchronously from the Camera app task, outside the LVGL lock. This keeps LVGL input/rendering available but can pause acquisition of the next camera frame during SD writes. A queued SD-writer task and bounded multi-frame buffer are future optimizations. The AVI index is finalized when stopped; unexpected power loss may leave an incomplete file.

## Performance and memory constraints

- Main board has classic ESP32, 4 MB flash, and no assumed PSRAM.
- Camera SPI starts at 8 MHz, with 1 KiB full-duplex DMA transactions.
- Main-side JPEG staging buffer is bounded to 48 KiB; the decoder uses small blocks.
- Keep the TFT and microSD on their existing SPI2 bus. The camera link uses SPI3 to avoid competing with display/SD transactions.
- Measure actual camera frame time, SPI transfer time, decode time, displayed FPS, dropped frames, heap free, and SD write latency.
- If 15–20 FPS cannot be sustained, keep UI responsive and reduce camera JPEG quality or frame rate before increasing resolution.

## Wired SPI implementation status

Implemented:
- Shared protocol header: `NNOS/camera-spi-protocol.h`.
- ESP32-CAM SPI slave, READY handshake, PING/CAPTURE_NEXT/READ_CHUNK/RELEASE_FRAME, bounded DMA buffers, and CRC32.
- Main-board SPI3 master, READY timeout, response validation, JPEG chunk reassembly, and frame release.
- Built-in Camera app with live preview, JPEG block decoding, displayed-FPS measurement, and still-photo saving.

Pending:
- Physical wiring and boot-strap validation.
- Hardware tests and 15–20 FPS benchmark.
- Video recording / MJPEG-AVI writer.

See [the wiring and protocol design](CAMERA_SPI_DESIGN.md) and [hardware test checklist](CAMERA_HARDWARE_TEST.md).
