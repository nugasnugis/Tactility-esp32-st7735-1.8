# NNOS

NNOS is a lightweight handheld-style operating system built on Tactility for a classic ESP32 (4 MB flash), a 160×128 ST7735 display, a shared-SPI microSD card, six navigation buttons, and an optional wired SPI ESP32-CAM companion.

## Current hardware target

- Main MCU: classic ESP32, 4 MB SPI flash, no PSRAM assumed.
- Display: ST7735, 160×128.
- Storage: microSD at `/sdcard`.
- Camera: separate AI-Thinker ESP32-CAM connected over wired SPI (SPI3 master on the main board, VSPI slave on the camera). The main ESP32 is the viewer/controller and the only microSD storage host; the ESP32-CAM has no microSD card.
- Input: UP, DOWN, LEFT, RIGHT, ENTER, BACK.

The pin mapping is maintained in [the device definition](../Devices/custom-st7735/custom,st7735.dts).

## Project principles

1. Keep the base firmware small enough for the 4 MB target.
2. Put user data, app packages, camera photos/videos, and staged downloads on the single microSD card attached to the TFT/main ESP32.
3. Treat add-on apps as native Tactility/ESP32 app binaries, not Android APKs.
4. Never claim an update succeeded until the new firmware has booted and passed validation.
5. Keep OV2640 capture on the ESP32-CAM, and keep JPEG decoding, display, and all media storage on the main ESP32. Main-board Wi-Fi is reserved for App Center and online apps.

## Implementation status

| Area | Status |
|---|---|
| Board/display/buttons/microSD definition | Existing device target |
| NNOS identity and architecture docs | Foundation branch |
| Built-in apps + App Center | Tactility launcher, Files, Image Viewer, settings, and NNOS App Center are included; NNOS Camera added |
| App Updater (microSD packages) | Architecture defined; runtime installer not yet implemented |
| ESP32-CAM companion firmware | SPI slave transport added; latest build validation pending; physical hardware validation not yet done |
| Camera live preview | SPI slave + main SPI3 master + built-in Camera viewer/JPEG block decode implemented; physical wiring and 15–20 FPS benchmark pending |
| Single-card camera storage | Still photos and MJPEG-AVI recordings save to `/sdcard/DCIM/NNOS`; writer performance pending hardware tests |
| System Updater (SD + Wi-Fi staging) | Separate design defined; download/staging implementation pending |
| Firmware Installer / recovery | Not implemented; protected recovery path required before writing firmware |
| OTA A/B rollback | Does not fit the current 4 MB partition layout with the current firmware image |

See [Update design](UPDATE_DESIGN.md), [App development](APP_DEVELOPMENT.md), [camera/single-card architecture](CAMERA_STREAM_DESIGN.md), [wired SPI protocol and pinout](CAMERA_SPI_DESIGN.md), and the [ESP32-CAM hardware test checklist](CAMERA_HARDWARE_TEST.md).
