# ESP32-CAM companion integration\n\nThe camera and storage architecture is maintained in [CAMERA_STREAM_DESIGN.md](CAMERA_STREAM_DESIGN.md). The system uses one microSD card on the main TFT/ESP32 board only. The ESP32-CAM sends transient live MJPEG frames over Wi-Fi; user-requested photos and recordings are stored by the main ESP32.\n\nThe camera firmware exposes `GET /stream.mjpg` for continuous live preview and `GET /capture` for a still JPEG. The main-board MJPEG receiver, JPEG decoder/display integration, photo writer, and MJPEG-AVI recorder remain implementation work.\n

## Topology

The main ESP32 runs NNOS and drives the ST7735 display. A separate ESP32-CAM handles the camera sensor and image capture, then serves a low-resolution stream over Wi-Fi.

```
NNOS ESP32  -- Wi-Fi / local network -->  ESP32-CAM
  ST7735                                  camera sensor
  buttons                                 JPEG/MJPEG endpoint
  microSD                                 capture storage (optional)
```

The camera module should join the same Wi-Fi network as the NNOS board. NNOS should discover it through a manually configured IP address first; discovery can be added later.

## Initial protocol

The first milestone should use a simple HTTP interface:

- `GET /api/status` — JSON health, firmware version, and camera readiness.
- `GET /capture` — one JPEG still.
- `GET /stream` — optional MJPEG stream, only after still-image capture is stable.
- `POST /api/capture` — trigger a still capture if the camera firmware needs an explicit trigger.

Use a small JPEG resolution and conservative frame rate. The main ESP32 should fetch one still at a time and decode/scale it in bounded memory. A continuous MJPEG stream is a later optimization, not a prerequisite.

## Security and reliability

- Keep the camera endpoint on the trusted local network.
- Do not expose an unauthenticated camera server to the public internet.
- Add a pairing token before enabling remote capture.
- Handle disconnects and timeouts without blocking the LVGL/UI task.
- Do not buffer a full high-resolution stream in RAM; use bounded chunks or single-frame requests.

## Milestones

1. Build and test the ESP32-CAM HTTP server independently.
2. Verify `/api/status` and `/capture` from a PC on the same Wi-Fi.
3. Add the NNOS Camera Viewer app to fetch a still image.
4. Add a low-FPS stream only if RAM and display refresh performance permit.
