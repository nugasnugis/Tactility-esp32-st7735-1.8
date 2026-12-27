# NNOS update architecture

## Separate update planes

NNOS intentionally separates application updates from operating-system firmware updates. They have different risk profiles and must not share an installer that can accidentally overwrite the active system image.

### 1. App Updater (independent, first implementation target)

Applications are packages on microSD and can be installed, replaced, enabled, or removed without writing the ESP32 firmware partition.

Proposed layout:

\`\`\`
/NNOS/
  apps/
    installed/
    staging/
  updates/
    apps/
      manifest.json
      packages/
  data/
  logs/
\`\`\`

The App Updater should:
- Read an app manifest containing app ID, version, target device/API compatibility, package size, and SHA-256.
- Stage downloads to a temporary file on microSD.
- Verify package size and digest before installation.
- Install to a new versioned directory, then atomically switch the active app metadata where the filesystem supports it.
- Keep the previous app package until the new version has launched successfully.
- Never write to the firmware partition.
- Require a publisher signature before enabling third-party/community repositories. SHA-256 alone only detects corruption, not publisher authenticity.

This path is independent of the 4 MB firmware partition and is the recommended first updater to implement.

### 2. System Updater (separate application/service)

The System Updater is a separate UI/service responsible for:
- Checking a release manifest over HTTPS.
- Downloading a firmware package over Wi-Fi, or discovering a package placed on microSD.
- Checking device model, hardware revision, firmware version, image length, SHA-256, and signature.
- Staging the exact same package format under \`/NNOS/updates/system/\`.
- Showing progress and refusing incompatible or incomplete packages.

The System Updater does not itself make an unsafe single-slot flash safe. It must hand the verified package to a recovery-capable installer and must not erase the running application.

### 3. Firmware Installer / recovery

The installer is deliberately a distinct boot-time component. Its job is to apply a staged firmware image only when the active application is no longer running, and to recover if power is lost during installation.

The exact recovery mechanism is not implemented yet. Candidate designs to evaluate:
1. A protected recovery image/boot path in internal flash, if a sufficiently small recovery image and partition map can be proven to fit.
2. An external serial/USB recovery procedure, which is the fallback for the current hardware.
3. A larger-flash hardware revision if fully automatic, rollback-capable OTA becomes a requirement.

Do not implement a normal application that erases or overwrites its own active factory partition. That is not a safe OTA design.

## Reuse Tactility's existing application installer

The App Updater should build on the app framework already present in this source tree instead of inventing a second package manager:

- \`app_install_package(source_path, package_id)\` installs a Tactility application package from a tar archive and verifies that the package ID matches the requested ID.
- The archive contains \`manifest.properties\` at its root and platform app binaries under the package's expected layout.
- The installer extracts to the app data/install area, registers app manifests, and has backup/restore behavior when replacing a package.
- \`app_uninstall(package_id)\` removes a package and unregisters its apps.
- The existing App Hub module already handles repository catalogues, package downloads, install/remove/update operations, and worker/event state.

This means the first NNOS App Updater milestone should be an NNOS-branded entry point/configuration for the existing App Hub, with microSD package import added as a source. It should not duplicate Tactility's package extraction, compatibility checks, or install rollback logic.

Before enabling this on the custom device, confirm that the app module, App Hub module, networking dependencies, and SD-backed data path are included in the generated device build. The current camera CI success does not validate this app-install path.

## Hardware constraint: 4 MB flash

The current 4 MB partition table uses one \`factory\` app partition of 4032 KiB, plus NVS and PHY data. It has no \`ota_0\` / \`ota_1\` pair and no OTA data partition.

The previously built firmware image was approximately 2.35 MiB. Two copies of that image would require approximately 4.7 MiB before accounting for the bootloader, partition table, NVS, and other data. Therefore conventional ESP-IDF A/B OTA with rollback cannot fit this board as it currently stands.

A separately compiled updater does not change this arithmetic: it still needs a safe way to replace the active system image. Likewise, downloading to microSD solves staging capacity, not internal-flash recovery.

**Do not change the 4 MB partition table to two OTA slots by guesswork.** A slot smaller than the actual image will fail, and a single-slot overwrite is not a safe in-application update strategy.

## Both delivery methods

The target supports both:
- **microSD delivery:** user places a signed firmware package in \`/NNOS/updates/system/\`.
- **Wi-Fi delivery:** System Updater downloads the same package from a configured HTTPS endpoint, then stages it on microSD.

Both transports feed one verifier and one installer. Transport code must never write directly to the active app partition.

## Firmware package convention

\`\`\`
/NNOS/updates/system/
  manifest.json
  firmware.bin
  firmware.sha256
  firmware.sig
\`\`\`

The manifest identifies target device, firmware version, minimum bootloader/partition compatibility, image size, and SHA-256 digest. A future release must authenticate packages with a public-key signature; a checksum alone does not prove publisher authenticity.

## Implementation status

- App package/update architecture: specified; runtime App Updater not implemented.
- System Updater UI and HTTPS/SD staging: not implemented.
- Firmware verifier/signature validation: not implemented.
- Recovery-capable installer: not implemented; firmware application intentionally disabled.
- Conventional A/B OTA: does not fit the current 4 MB layout with the current firmware image.

The first safe implementation milestone is the App Updater, because it can be built and tested without changing the bootloader or risking the system firmware.
