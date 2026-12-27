# NNOS app packages

NNOS will use the native application model provided by Tactility. Apps are separate from the base firmware and may be stored on microSD, so adding an app does not require reflashing the device firmware.

## SD-card layout

```
/NNOS/
  apps/
    <app-id>/
      manifest.json
      app.elf
      assets/
  data/
  downloads/
  updates/
```

## Manifest draft

```json
{
  "format": 1,
  "id": "org.nnos.example",
  "name": "Example",
  "version": "1.0.0",
  "runtime": "tactility-esp32",
  "entry": "app.elf",
  "architecture": "xtensa-esp32",
  "min_firmware": "0.1.0"
}
```

This is an NNOS package convention, not yet a runtime-enforced schema. The installer must validate paths, reject path traversal, check available storage, and verify package hashes before registering an app.

## App constraints

- Apps must be compiled for the exact ESP32 target and compatible Tactility app ABI/runtime.
- Android APKs, desktop executables, and arbitrary scripts are not directly installable.
- The classic ESP32 has limited RAM and no assumed PSRAM; camera decoding, large web pages, and heavy media processing belong on a companion device/server.
- App permissions should be explicit (network, filesystem, camera-stream access) before an app manager is shipped.

## Planned built-in apps

The initial app set is intentionally small: Settings, File Browser, Gallery (SD images), Camera Viewer (ESP32-CAM stream), and a lightweight Network/Google Search client. A WhatsApp app can only be a small API-backed companion client; it cannot run the Android WhatsApp application on this MCU.
