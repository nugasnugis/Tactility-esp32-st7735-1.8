# NNOS firmware update design

## Hardware constraint: 4 MB flash

The current 4 MB partition table uses one `factory` app partition of 4032 KiB, plus NVS and PHY data. It has no `ota_0` / `ota_1` pair and no OTA data partition.

The previously built firmware image was approximately 2.35 MiB. Two copies of that image would require approximately 4.7 MiB before accounting for the bootloader, partition table, NVS, and other data. Therefore conventional ESP-IDF A/B OTA with rollback cannot fit this board as it currently stands.

**Do not change the 4 MB partition table to two OTA slots by guesswork.** A slot smaller than the actual image will fail, and a single-slot overwrite is not a safe in-application update strategy.

## What "both" means for the target design

NNOS targets both update delivery methods:

- **microSD delivery:** user places a signed/hashed firmware package in `/sdcard/NNOS/updates/`.
- **Wi-Fi delivery:** updater downloads the same package from a configured HTTPS endpoint, then stages it on microSD.

Both transports should feed one verifier and one installer. The transport must never write directly to the active app partition.

## Safe installer requirement

A safe installer must run when the current application is not being erased and must be able to recover from power loss. On this 4 MB layout, that requires one of the following before firmware installation is enabled:

1. Reduce the application image enough to fit two OTA slots plus bootloader/partition overhead, then validate the exact partition map and image size; or
2. Add a separately designed recovery/bootloader mechanism with enough protected space and a tested power-loss recovery path; or
3. Use an external serial/USB flashing recovery procedure.

The current layout does not provide enough space for option 1 based on the last known image size. Option 2 is not implemented and must not be improvised by erasing the running factory app.

## Package convention

```
/NNOS/updates/
  manifest.json
  firmware.bin
  firmware.sha256
```

The manifest must identify the target device, firmware version, minimum bootloader/partition compatibility, image size, and SHA-256 digest. A future release should also authenticate packages with a public-key signature; a checksum alone detects corruption but does not prove publisher authenticity.

## Current status

This branch defines the package contract and documents the hardware limitation. It intentionally does not expose a nonfunctional "Update now" action. Wi-Fi download and SD staging can be implemented independently, but applying the staged image remains disabled until a safe installer is available.
