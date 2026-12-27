# NNOS ESP32-CAM companion — AI-Thinker

This firmware runs on a separate AI-Thinker ESP32-CAM with OV2640. It is not flashed to the main ESP32/ST7735 board.

## Current implementation

- AI-Thinker OV2640 pin mapping.
- QQVGA (160×120) JPEG capture profile for the 160-pixel ST7735 width.
- Wired SPI slave transport with READY handshake.
- Fixed 1 KiB full-duplex DMA transactions.
- PING, CAPTURE_NEXT, READ_CHUNK, and RELEASE_FRAME commands.
- Packet sequence/frame IDs and CRC32 validation.
- No camera-side microSD and no camera Wi-Fi data path. The main ESP32 owns the only microSD card and handles App Center/network access separately.

The camera's SPI protocol is shared in `NNOS/camera-spi-protocol.h`; see [the wiring and protocol design](../CAMERA_SPI_DESIGN.md).

## Build and upload

Install PlatformIO Core, then run from this directory:

    pio run
    pio run -t upload
    pio device monitor

The environment is `ai_thinker_esp32cam`.

## First-time flashing

1. Connect the AI-Thinker board to a USB-to-TTL adapter or ESP32-CAM-MB programmer.
2. For serial flashing, connect GPIO0 to GND while uploading, then disconnect GPIO0 and reset to run.
3. Open the serial monitor at 115200 baud.
4. Confirm the serial output reports OV2640 initialization and wired SPI transport startup.
5. Power the camera and main board, connect common GND, and wire SPI according to [CAMERA_SPI_DESIGN.md](../CAMERA_SPI_DESIGN.md).

## SPI pins on the camera

| Signal | ESP32-CAM GPIO |
|---|---:|
| SCLK | 14 |
| MOSI (input) | 13 |
| MISO (output) | 12 |
| CS (active low) | 15 |
| READY (output) | 2 |

GPIO12, GPIO15, and GPIO2 are boot-strapping pins. Follow the external pull-down/pull-up resistor requirements in the wiring design before attaching the cable. Use 3.3 V logic only and a short cable for initial testing.

## Main-board behavior

The main ESP32 sends a PING, requests a fresh JPEG frame, reads it in bounded chunks, validates packet CRCs, then releases the camera framebuffer. The built-in Camera app decodes the 160×120 JPEG in blocks, displays it on ST7735, and saves requested still photos to the main board's `/sdcard/DCIM/NNOS`.

Video recording is performed by the main ESP32 Camera app as MJPEG-in-AVI; the camera board only supplies JPEG frames. The 15–20 FPS target and AVI playback have not been hardware-validated.

## Power

Use a stable 5 V supply for the AI-Thinker board. Do not connect the two boards' 5 V rails together. Connect GND between boards. Never apply 5 V to an ESP32 GPIO.

## CI validation

The `Build NNOS ESP32-CAM` workflow compiles this PlatformIO environment on pushes to `nnos/**` when this directory changes. A successful CI build confirms compilation only; it does not verify OV2640 operation, SPI signal integrity, boot-strap levels, power stability, or interoperability with the main-board firmware. Those checks remain in [the hardware test checklist](../CAMERA_HARDWARE_TEST.md).
