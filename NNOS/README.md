# NNOS

NNOS is a lightweight handheld-style operating system built on Tactility for a classic ESP32 (4 MB flash), a 160×128 ST7735 display, a shared-SPI microSD card, six navigation buttons, and an optional ESP32-CAM companion.

## Current hardware target

- Main MCU: classic ESP32, 4 MB SPI flash, no PSRAM assumed.
- Display: ST7735, 160×128.
- Storage: microSD at `/sdcard`.
- Camera: separate ESP32-CAM board connected over Wi-Fi. The main ESP32 is the viewer/controller, not the camera sensor host.
- Input: UP, DOWN, LEFT, RIGHT, ENTER, BACK.

The pin mapping is maintained in [the device definition](../Devices/custom-st7735/custom,st7735.dts).

## Project principles

1. Keep the base firmware small enough for the 4 MB target.
2. Put user data, app packages, camera captures, and staged downloads on microSD.
3. Treat add-on apps as native Tactility/ESP32 app binaries, not Android APKs.
4. Never claim an update succeeded until the new firmware has booted and passed validation.
5. Keep camera capture and heavier network work on the ESP32-CAM or a trusted companion service.

## Implementation status

| Area | Status |
|---|---|
| Board/display/buttons/microSD definition | Existing device target |
| NNOS identity and architecture docs | Foundation branch |
| App Updater (microSD packages) | Architecture defined; runtime installer not yet implemented |
| ESP32-CAM companion firmware | AI-Thinker HTTP camera service added; CI build and hardware validation pending |
| System Updater (SD + Wi-Fi staging) | Separate design defined; download/staging implementation pending |
| Firmware Installer / recovery | Not implemented; protected recovery path required before writing firmware |
| OTA A/B rollback | Does not fit the current 4 MB partition layout with the current firmware image |

See [Update design](UPDATE_DESIGN.md), [App development](APP_DEVELOPMENT.md), and [ESP32-CAM integration](ESP32_CAM.md).
