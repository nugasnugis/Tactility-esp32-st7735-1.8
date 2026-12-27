# NNOS ESP32-CAM hardware validation

> Status: camera and main-board firmware have not yet been validated together on physical hardware. A successful GitHub Actions build does not verify the OV2640 sensor, SPI signal integrity, boot-strapping behavior, photo storage, or live FPS.

## Boards

- Main board: classic ESP32, 4 MB flash, ST7735 160×128, one microSD card.
- Camera board: AI-Thinker ESP32-CAM with OV2640.
- Camera transport: wired SPI. The ESP32-CAM does not use Wi-Fi for camera transport and has no microSD card.
- App Center and other online apps use Wi-Fi on the main board, independently of the camera cable.

## Before first flash

- Use a stable 5 V supply for the AI-Thinker board.
- Do not connect the two boards' 5 V rails together.
- Connect common GND.
- Use USB-TTL or ESP32-CAM-MB for programming. Connect GPIO0 to GND while flashing; remove it and reset to boot normally.
- Serial monitor: 115200 baud.
- Flash the PlatformIO artifact from `NNOS/ESP32-CAM/` to the AI-Thinker board only. It is not the main ST7735 firmware.

## Wired SPI pinout

| Signal | Main ESP32 (master) | AI-Thinker ESP32-CAM (slave) |
|---|---:|---:|
| SCLK | GPIO13 | GPIO14 |
| MOSI | GPIO21 | GPIO13 |
| MISO | GPIO34 (input-only) | GPIO12 |
| CS (active low) | GPIO15 | GPIO15 |
| READY | GPIO35 (input-only) | GPIO2 |
| GND | GND | GND |

All signals are 3.3 V. Never apply 5 V to an ESP32 GPIO.

### Boot-strapping precautions

Before connecting permanently:
- Add 10 kΩ pull-down from camera GPIO12 (MISO) to GND so the camera samples the required low flash-voltage strap at reset.
- Add 10 kΩ pull-down from camera GPIO2 (READY) to GND so READY stays low during reset.
- Add 10 kΩ pull-up from camera GPIO15 (CS) to 3.3 V so CS is inactive during reset.
- Keep main GPIO15 high during reset; it is also a strapping pin.
- Keep the cable short for the first test. Start at the master's configured 8 MHz SPI clock.

The pin map is a proposed wiring plan, not a claim of physical validation. Verify no additional peripherals on the actual development boards use these pins.

## Test sequence

1. Flash both boards with the latest branch builds.
2. Connect the SPI cable and common ground. Power the camera from a stable supply.
3. Confirm the camera serial log reports OV2640 initialized and SPI slave ready.
4. Boot the main board and open **Camera** from the launcher.
5. Confirm the app detects the camera and displays live frames.
6. Press **Shot** and confirm a JPEG appears under `/sdcard/DCIM/NNOS`.
7. Repeat capture several times and open the images in Gallery/Files.
8. Press **Rec**, record for at least 30 seconds, then press **Rec** again to finalize the AVI.
9. Copy the AVI to a PC and verify it plays, has the expected duration, and has no corrupt frames.
10. Leave preview running for at least five minutes. Watch for resets, freezes, corrupted frames, or camera disconnects.

## Measurements to record

- Camera boot success with the cable attached.
- Main-to-camera PING success.
- JPEG frame width/height and byte size.
- JPEG chunk CRC/reassembly errors.
- Still-photo file size and whether the file opens.
- AVI file size, playback duration, frame count, and playback integrity.
- Measured displayed FPS (target 15–20, not guaranteed).
- Heap free before and during preview.
- Camera supply voltage stability and board temperature by touch/measurement.

## Results log

Do not mark an item passed until it has been tested on the actual hardware.

| Test | Result | Notes |
|---|---|---|
| Camera flash and boot | Not tested | |
| OV2640 initialization | Not tested | |
| Camera SPI slave initialization | Not tested | |
| Both boards boot with cable attached | Not tested | |
| Main master PING/HELLO | Not tested | |
| JPEG capture and chunk reassembly | Not tested | |
| Live preview stability | Not tested | |
| Still photo saved to main microSD | Not tested | |
| Gallery opens saved JPEG | Not tested | |
| Record/stop creates valid AVI | Not tested | |
| AVI plays on PC without corruption | Not tested | |
| Measured FPS (target 15–20) | Not tested | |
| Five-minute preview soak test | Not tested | |

## Recording note

The Camera app now has an initial MJPEG-in-AVI recorder that writes synchronously to the main microSD card. Test playback, frame timing, file finalization, and performance during live preview. The 15–20 FPS target has not been verified, and recording may reduce frame rate.
