# NNOS camera and single-card storage architecture

## Hardware topology

NNOS uses exactly one microSD card: the slot on the main ESP32/ST7735 board.

```
AI-Thinker ESP32-CAM + OV2640
  camera sensor
  SPI slave transport
  JPEG frame capture
          |
          | Wired SPI + READY handshake
          v
Main ESP32 running NNOS
  MJPEG receiver / JPEG decoder
  ST7735 live preview
  capture + recording controller
  one microSD card in the TFT board
```

The ESP32-CAM is a camera/network companion only. It does not store photos or videos locally. Every saved capture is transferred to the main ESP32 and written to its microSD card.

## Two distinct data paths

### Live preview (not a recording)

- The camera continuously captures fresh OV2640 frames when requested by the main board.
- The ESP32-CAM sends each JPEG frame over the dedicated SPI link in bounded chunks.
- The main ESP32 receives and decodes frames continuously, then updates the ST7735.
- Wi-Fi is not used for the normal camera data path.
- Preview frames are transient RAM data. They are not written to microSD unless the user explicitly starts recording.
- Initial camera stream profile: QQVGA (160×120) JPEG, selected to fit the 160-pixel display width and reduce Wi-Fi bandwidth/latency.
- Target: 15–20 FPS. This is a performance target to measure on hardware, not a guaranteed rate. Report actual FPS, dropped frames, decode time, and RSSI in the viewer diagnostics.

The 160×120 frame can be centered vertically on the 160×128 ST7735 with four black rows above and below. A later crop/scale option can use the full display.

### Photo capture

1. User presses Capture in NNOS.
2. NNOS sends CAPTURE_NEXT over SPI and reads the frame metadata.
3. Main ESP32 reads all JPEG chunks, validates their CRCs, and writes the JPEG to the single microSD card.
4. UI reports success only after the file is closed and checked.

A higher still-image resolution can be selected for a one-shot capture after the live-preview path is stable.

### Video recording

Recording is an explicit user action and is separate from live preview. The intended first recording format is MJPEG-in-AVI: the main ESP32 receives the same live JPEG frame stream, wraps frames in an AVI container, and writes the result to the main microSD card.

The recorder must use bounded buffering and a separate SD-writer task so a slow card write does not block display refresh. If buffers fill, it must count/report dropped frames rather than corrupting the file. The file must be finalized cleanly when the user stops recording; unexpected power loss may leave an unfinalized recording.

No recording endpoint or AVI writer is claimed implemented yet.

## Performance and bottleneck plan

- Start at QQVGA 160×120. Measure 15–20 FPS before increasing resolution.
- Keep camera JPEG frames compressed over SPI; do not send raw RGB565 over the cable.
- Decode JPEG directly into a bounded 160×120/160×128 display buffer or use a streaming decoder callback. Avoid allocating a full VGA RGB framebuffer.
- Use a small fixed frame-buffer pool between network receive, decode/display, and SD writer.
- Keep the TFT and microSD on their existing shared SPI bus with separate chip-selects. Access must be serialized by the SPI driver; SD writes can temporarily delay display transfers.
- Use a quality microSD card and sequential writes. Benchmark the actual card while preview is running.
- Record diagnostics: received FPS, displayed FPS, dropped frames, average JPEG bytes, Wi-Fi RSSI, decode time, SD write latency, and buffer high-water mark.
- If the target cannot be sustained, preserve a responsive preview first and lower JPEG quality or frame rate before increasing resolution.

## Security

Keep the camera and main board on a trusted LAN. The current HTTP endpoint has no TLS or pairing-token authentication. Do not expose it through router port forwarding. Add device pairing/authentication before using the camera on untrusted networks.


## Wired SPI implementation status

The shared packet layout and ESP32-CAM SPI-slave transport are implemented in `NNOS/camera-spi-protocol.h` and `NNOS/ESP32-CAM/src/spi_transport.cpp`. The camera exposes PING, CAPTURE_NEXT, READ_CHUNK, and RELEASE_FRAME over 1 KiB full-duplex transactions with a READY line and payload CRC32.

The main-board SPI3 master driver, Camera Viewer UI, SD capture writer, and end-to-end benchmark remain pending. See [the wiring and protocol design](CAMERA_SPI_DESIGN.md). The ESP32-CAM still retains the old HTTP routes as a temporary diagnostic/compatibility path; the normal design is wired SPI.
