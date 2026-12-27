# NNOS ESP32-CAM companion — AI-Thinker

This is firmware for a separate AI-Thinker ESP32-CAM board with an OV2640 sensor. It is not flashed to the main ESP32 that drives the ST7735 display.

## First milestone

- AI-Thinker OV2640 pin mapping.
- Wi-Fi station mode with credentials stored in NVS using Preferences.
- First-boot/fallback setup access point with a per-device password.
- GET /api/status returns JSON health information.
- GET /capture returns one JPEG still.
- VGA capture when PSRAM is detected; QVGA fallback otherwise.
- No Wi-Fi password or other secret is committed to the repository.

## Build and upload

Install PlatformIO Core, then run from this directory:

    pio run
    pio run -t upload
    pio device monitor

The environment is ai_thinker_esp32cam.

## First-time Wi-Fi setup

1. Connect the AI-Thinker board to a USB-to-TTL adapter or ESP32-CAM-MB programmer.
2. For serial flashing, connect GPIO0 to GND while uploading, then disconnect GPIO0 and reset to run.
3. Open the serial monitor at 115200 baud.
4. If no Wi-Fi credentials are saved, the board starts an access point named NNOS-CAM-XXXX.
5. The generated AP password and setup URL are printed to serial.
6. Connect to that AP and open the printed URL. Submit the Wi-Fi SSID/password.
7. Credentials are stored in NVS and the board restarts. Find its LAN IP from serial output or your router.

If the configured network cannot be reached, the board falls back to the setup AP.

## HTTP API

- GET /api/status — device identity, camera readiness, Wi-Fi state, IP, RSSI, and successful capture count.
- GET /capture — one JPEG image with content type image/jpeg.
- GET /setup — Wi-Fi setup form.

Test from a PC on the same network:

    curl http://CAMERA_IP/api/status
    curl http://CAMERA_IP/capture --output nnos-capture.jpg

The first milestone deliberately uses still images, not MJPEG. This bounds memory use and lets the main ESP32 fetch one frame at a time. A stream endpoint and NNOS viewer will be added after still capture is validated on hardware.

## Hardware notes

- Board: AI-Thinker ESP32-CAM with OV2640.
- GPIO4 is the onboard flash LED; this firmware keeps it off.
- Use a stable 5 V supply. Camera and Wi-Fi current peaks can cause brownouts with weak USB-TTL 3.3 V supplies.
- Do not connect the main board's SPI display/SD wiring to the camera module; the camera board is a separate Wi-Fi companion.

## Security

The setup AP password is generated from the chip MAC and printed locally to serial. Keep the camera on a trusted LAN. Do not port-forward its HTTP endpoints to the public internet. Add a pairing token and TLS before exposing images or controls beyond the trusted LAN.
