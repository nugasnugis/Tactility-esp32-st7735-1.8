# NNOS ESP32-CAM hardware validation

> Status: firmware build-tested in GitHub Actions; **not yet tested on a physical AI-Thinker ESP32-CAM**. Passing compilation does not verify the OV2640 sensor, camera pin map, Wi-Fi provisioning, power supply, HTTP responses, or sustained MJPEG streaming.

## Before first flash

- Board: AI-Thinker ESP32-CAM with OV2640.
- Use a stable 5 V supply capable of handling Wi-Fi transmit and camera current peaks. Avoid powering the board from a weak USB-TTL 3.3 V output.
- Connect USB-TTL TX to U0R, RX to U0T, GND to GND, and 5 V to 5V.
- Hold GPIO0 to GND while resetting/powering up to enter download mode. Remove GPIO0 from GND and reset after flashing.
- Serial monitor: 115200 baud.
- Flash the camera firmware artifact produced by the `Build NNOS ESP32-CAM` workflow. This is a separate firmware from the main ST7735 board.

## First boot and Wi-Fi provisioning

1. Open the serial monitor and reset the camera board.
2. Confirm camera initialization succeeds. If it reports an error, record the hexadecimal error code.
3. With no saved Wi-Fi credentials, the board should start an access point named `NNOS-CAM-XXXX`. The password is printed on serial.
4. Connect a phone or computer to that AP and open `http://192.168.4.1/`.
5. Enter the same 2.4 GHz Wi-Fi network that the main ESP32 will use. Save and allow the camera to restart.
6. Read the assigned station IP from serial output.

## Endpoint checks

Replace `CAMERA_IP` with the station IP printed by the board.

```sh
curl --max-time 5 -i http://CAMERA_IP/api/status
curl --max-time 10 -o nnos-test.jpg http://CAMERA_IP/capture
file nnos-test.jpg
```

Expected:
- `/api/status` returns HTTP 200 JSON with `camera_ready: true`, `wifi_connected: true`, and `stream_path: /stream.mjpg`.
- `/capture` returns a valid JPEG image. Open it and check orientation, focus, exposure, and image artifacts.
- A failed capture must be treated as a hardware/firmware failure; a successful compile is not evidence that capture works.

## Live stream check

Run for a short interval first:

```sh
timeout 10s curl --no-buffer http://CAMERA_IP/stream.mjpg -o nnos-stream.mjpg
ls -lh nnos-stream.mjpg
```

The output is a multipart MJPEG byte stream, not a single JPEG. Confirm it grows during the test and that a compatible MJPEG viewer can display moving frames. Then leave it running for several minutes and watch for resets, stalled output, or overheating.

The initial source profile is QQVGA 160x120 JPEG. Record actual sustained frame rate, Wi-Fi RSSI, average frame size, and whether the stream remains stable. Do not claim the 15–20 FPS target until measured.

## Known limitation

The current camera firmware uses Arduino `WebServer` and handles the continuous stream in one synchronous request handler. While a client holds `/stream.mjpg` open, other HTTP routes may not be serviced until the stream ends. This is acceptable only as an initial single-viewer prototype; before adding concurrent status/configuration clients, move streaming to a separate server/task or an asynchronous server design.

## Security

The current HTTP API has no authentication or TLS. Keep it on a trusted private LAN. Do not expose it through port forwarding.

## Results log

Do not mark any item passed until it has been tested on the actual board.

| Test | Result | Notes |
|---|---|---|
| Flash and boot | Not tested | |
| OV2640 initialization | Not tested | |
| Setup AP and credential save | Not tested | |
| Station Wi-Fi connection | Not tested | |
| `/api/status` | Not tested | |
| Still JPEG capture | Not tested | |
| MJPEG stream | Not tested | |
| Sustained stream stability | Not tested | |
| Measured FPS (target 15–20) | Not tested | |


## Wired SPI test (current target)

The normal camera link is now SPI, not Wi-Fi. Follow [CAMERA_SPI_DESIGN.md](CAMERA_SPI_DESIGN.md) for the full pinout and strap-resistor notes.

| Signal | Main ESP32 | AI-Thinker ESP32-CAM |
|---|---:|---:|
| SCLK | GPIO13 | GPIO14 |
| MOSI | GPIO21 | GPIO13 |
| MISO | GPIO34 | GPIO12 |
| CS | GPIO15 | GPIO15 |
| READY | GPIO35 | GPIO2 |
| GND | GND | GND |

Before connecting:
- Verify both boards use 3.3 V logic.
- Fit the recommended 10 kΩ strap resistors on camera GPIO12, GPIO2, GPIO15 and preserve main GPIO15's high boot level.
- Use a common ground. Do not connect the two 5 V rails together.
- Keep the SPI cable short for the initial 8–10 MHz test.

Current camera firmware SPI slave commands are PING, CAPTURE_NEXT, READ_CHUNK, and RELEASE_FRAME. The main-board SPI master driver is not implemented yet, so this section is a wiring/protocol readiness checklist, not an instruction that the end-to-end camera preview is already usable.

| SPI test | Result | Notes |
|---|---|---|
| Both boards boot with cable attached | Not tested | |
| Main master receives camera PING/HELLO | Pending master driver | |
| Capture metadata over SPI | Pending master driver | |
| JPEG chunk CRC and reassembly | Pending master driver | |
| Frame release and next-frame cycle | Pending master driver | |
| Sustained live preview | Pending master + UI | |
| Measured FPS (target 15–20) | Not tested | |
