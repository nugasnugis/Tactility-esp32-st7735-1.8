# NNOS ESP32 ST7735 (1.8")

Device definition for NNOS on a classic ESP32 board with 4 MB flash, a 160×128 ST7735 SPI display, shared-SPI microSD storage, and six navigation buttons.

## Hardware configuration

| Function | GPIO |
|---|---:|
| SPI SCLK | 18 |
| SPI MOSI | 23 |
| SPI MISO | 19 |
| TFT CS | 5 |
| microSD CS | 4 |
| TFT DC | 17 |
| TFT RESET | 16 |
| TFT backlight / BLK | 22 |
| UP | 32 |
| DOWN | 33 |
| LEFT | 27 |
| RIGHT | 14 |
| ENTER | 25 |
| BACK | 26 |

The display is configured for 160×128 pixels, swapped axes, mirrored Y, BGR color order, and a 20 MHz SPI pixel clock. The SD card shares SPI2 at 20 MHz and is mounted at `/sdcard` for user data.

All six buttons use internal pull-ups and active-low logic. The GPIO controller count is 40, matching the classic ESP32 GPIO index range; the highest GPIO used by this board is GPIO33.

## Flash and update constraints

The target uses the 4 MB application partition layout. It currently has one factory app slot, not dual OTA slots. See [NNOS update design](../../NNOS/UPDATE_DESIGN.md) before attempting firmware updates.

## Build

Select the device with `python device.py custom-st7735`. GitHub Actions discovers this board from `device.properties` and builds its firmware using the repository's ESP-IDF workflow.


## Wired ESP32-CAM companion

The optional AI-Thinker ESP32-CAM uses a separate SPI3/VSPI link; it does not share the display/microSD SPI2 bus.

| Camera link signal | Main ESP32 GPIO |
|---|---:|
| SCLK | 13 |
| MOSI | 21 |
| MISO | 34 (input-only) |
| CS | 15 |
| READY | 35 (input-only) |

These pins are reserved by the NNOS camera master module. GPIO15 is a boot-strapping pin and must remain high during reset. The camera board's matching pinout and pull resistor requirements are documented in [NNOS camera SPI design](../../NNOS/CAMERA_SPI_DESIGN.md).
