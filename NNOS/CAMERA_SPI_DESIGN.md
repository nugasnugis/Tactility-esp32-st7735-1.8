# NNOS wired camera: SPI transport

## Chosen topology

The camera link is wired SPI, not Wi-Fi. The AI-Thinker ESP32-CAM captures OV2640 JPEG frames and exposes them to the main ESP32 over a dedicated SPI host. The main ESP32 remains responsible for decoding, display, capture controls, and the only microSD card.

The camera firmware contains an SPI-slave transport implementation in `NNOS/ESP32-CAM/src/spi_transport.cpp`. It uses 1 KiB fixed-size full-duplex transactions, a READY handshake, packet sequence numbers, frame IDs, and CRC32 on each packet payload.

Protocol definitions are shared in `NNOS/camera-spi-protocol.h`.

## Proposed wiring

All signals are 3.3 V logic. Connect grounds together. Do not connect the 5 V rails of the two boards together; power the ESP32-CAM from a stable 5 V supply sized for camera current peaks, and power the main board according to its normal supply design.

| Signal | Main ESP32 (SPI master) | AI-Thinker ESP32-CAM (SPI slave) |
|---|---:|---:|
| SCLK | GPIO13 | GPIO14 |
| MOSI (master → camera) | GPIO21 | GPIO13 |
| MISO (camera → master) | GPIO34 (input-only) | GPIO12 |
| CS (active low) | GPIO15 | GPIO15 |
| READY (camera → master) | GPIO35 (input-only) | GPIO2 |
| GND | GND | GND |

The main board uses SPI3/VSPI for this link. Its existing TFT and microSD devices remain on SPI2, with their existing chip-selects and pins unchanged.

### Boot-strapping precautions

Several AI-Thinker camera pins are also ESP32 strapping pins. Before wiring permanently, verify reset behavior with the actual boards:
- Add a 10 kΩ pull-down from camera GPIO12 (MISO) to GND so the ESP32-CAM still samples the required low flash-voltage strap at reset.
- Add a 10 kΩ pull-down from camera GPIO2 (READY) to GND so READY remains low during reset.
- Add a 10 kΩ pull-up from camera GPIO15 (CS) to 3.3 V so CS is inactive during reset.
- Keep main GPIO15 high during reset; it is also a strapping pin.
- Do not connect either board's 5 V pin to any SPI signal. Never apply 5 V logic to ESP32 GPIOs.

The GPIO assignments are a proposed wiring plan for the current board definitions, not a claim of physical validation. Check that no additional peripherals are connected to these pins on the actual development boards.

## Transaction model

Every transaction is exactly 1024 bytes:
- 20-byte `NnosCamSpiHeader`
- up to 1004 bytes of payload
- payload CRC32 in the header

The camera stages one response. READY is high while that response is available. The master waits for READY, clocks one 1024-byte transaction containing its next request, and receives the previously staged response. The camera validates and processes the request, stages its response, and asserts READY again. The master then clocks a NOP transaction to receive the response to the command it just sent. The NOP is an explicit pipeline flush; the implementation uses this two-transaction exchange for each command.

Commands:
- `NOP`: pipeline flush / no-op acknowledgment.
- `PING`: protocol and capability handshake.
- `CAPTURE_NEXT`: capture and hold one fresh JPEG frame; returns dimensions and byte length.
- `READ_CHUNK`: read a bounded portion of the held JPEG frame.
- `RELEASE_FRAME`: release the camera frame buffer after the main board has received the whole image.

The master validates magic, protocol version, sequence, frame ID, payload length, and CRC before consuming data. It releases the held frame after successful reassembly and attempts release after transfer failures. A dedicated recovery/reset command is still future work.

## Current implementation boundary

Implemented in the camera firmware:
- SPI slave initialization on VSPI.
- READY handshake output; the DMA transaction is queued before READY is asserted.
- PING, CAPTURE_NEXT, READ_CHUNK, and RELEASE_FRAME request handling.
- Fixed-size DMA-capable buffers and payload CRC32.
- Frame IDs and bounded chunk reads.

Implemented in the main firmware:
- SPI3 master driver with READY timeout, packet validation, CRC checks, JPEG chunk reassembly, and frame release.
- Built-in Camera app registered in the ESP32 firmware.
- QQVGA JPEG block decoding to RGB565 for the ST7735.
- Still-photo saving to `/sdcard/DCIM/NNOS`.
- MJPEG-in-AVI recording with final index generation (initial synchronous SD writer; performance optimization remains pending).
- Live FPS measurement in the Camera app (not yet hardware-validated).

Not implemented yet:
- Hardware validation of wiring, boot straps, and signal integrity.
- End-to-end throughput and 15–20 FPS benchmark on the actual boards.

The camera firmware is SPI-only; its old HTTP/Wi-Fi server and provisioning code have been removed.

## Performance targets

Start with QQVGA 160×120 JPEG. Use a 1 KiB transaction at an initial SPI clock of 8–10 MHz, then measure with short wires and the actual boards. The achievable frame rate depends on JPEG size, command overhead, SPI driver scheduling, camera capture time, decoder time, and TFT refresh. Do not claim 15–20 FPS until measured on hardware.

Keep the camera framebuffer held only while its chunks are being transferred. The main board should use a bounded JPEG buffer or a bounded streaming pipeline and must not allocate a full VGA RGB framebuffer.
