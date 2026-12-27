# NNOS app packages

NNOS uses Tactility's native application model. Apps are separate from the base firmware and can be installed or updated without reflashing the system firmware.

## Use the native Tactility package format

Do not use the earlier JSON manifest sketch for installable packages. The app installer in this repository expects a TAR package with a root-level \`manifest.properties\` file. The package parser validates app IDs, names, version fields, SDK compatibility, platform binaries, and optional device requirements.

A minimal v2 single-app manifest looks like:

\`\`\`properties
manifest.version=2
app.id=org.nnos.example
app.name=NNOS Example
app.version.name=1.0.0
app.version.code=1
target.sdk=0.8.0
requires.device.id=custom-st7735
\`\`\`

The archive layout for the ESP32 target includes:

\`\`\`
manifest.properties
bin/
  esp32/
    app.elf
\`\`\`

Use the exact SDK version and package layout produced by the matching Tactility app build. The sample values above are illustrative and must be synchronized with the actual firmware SDK version before publishing a package.

## Existing installer APIs

The source tree already provides:
- \`app_install_package(source_path, package_id)\` — installs a TAR package and enforces the expected package ID.
- \`app_uninstall(package_id)\` — removes an installed package.
- \`app_install_is_active()\` — reports whether package installation is active.
- \`app_manager_for_each_package()\` and related APIs — enumerate installed packages.

The installer extracts the archive into the app install area, registers the app, and uses backup/restore behavior when replacing a package. It also rejects unsafe TAR entry paths. NNOS should reuse this implementation rather than writing another ELF loader or TAR extractor.

Tactility's App Hub module already supports repository catalogues, package download, install, remove, and update operations. The planned NNOS App Manager should initially provide an NNOS-friendly launcher entry point and a microSD package-import flow that calls the native installer.

## SD-card layout

User files and package staging live on microSD:

\`\`\`
/NNOS/
  apps/
    incoming/
  downloads/
  data/
  updates/
    apps/
\`\`\`

The actual installed-app directory is managed by Tactility's app subsystem and data-path configuration. Do not manually move installed packages or assume the directory above is the runtime install path.

## Package validation and trust

- Validate package ID, version, SDK compatibility, target platform, and optional device ID.
- Check available SD/data storage before staging.
- Verify package size and SHA-256 before installation.
- SHA-256 detects corruption but does not authenticate the publisher. Require a signed repository/catalogue or package signature before enabling third-party repositories.
- Never extract untrusted archives outside the app install directory.
- Keep the previous package until the replacement has been registered and its modules loaded successfully; rely on the native installer rollback behavior.

## App constraints

- Apps must be compiled for the exact ESP32 target and compatible Tactility app ABI/runtime.
- Android APKs, desktop executables, and arbitrary scripts are not directly installable.
- The classic ESP32 has limited RAM and no assumed PSRAM; camera decoding, large web pages, and heavy media processing belong on a companion device/server.
- App permissions should be explicit before enabling third-party packages.

## Planned built-in apps

The initial app set is intentionally small: Settings, File Browser, Gallery (SD images), Camera Viewer (ESP32-CAM still/stream), and a lightweight Network/Google Search client. A WhatsApp app can only be a small API-backed companion client; it cannot run the Android WhatsApp application on this MCU.


## Built-in apps and downloadable apps

The firmware already links Tactility's `app-module` and `app-hub-module` from `Tactility/CMakeLists.txt`. `Tactility/Source/InitApps.cpp` registers the built-in App Hub, Files, Image Viewer, Notes, Terminal, launcher, and system settings apps. This provides the initial built-in + downloadable-app foundation without adding a second package manager. The new NNOS Camera app is registered by `Tactility/Source/InitApps.cpp` on ESP-IDF builds and uses the `nnos-camera-module` SPI3 master API.

NNOS application direction:

| App | Initial implementation source | Purpose |
|---|---|---|
| Launcher | Existing Tactility launcher, NNOS branding to follow | Home screen and app navigation |
| App Center | Existing Tactility App Hub | Browse, install, update, and remove compatible packages over Wi-Fi |
| Files | Existing Tactility Files app | Browse the main microSD card |
| Gallery | Existing Tactility Image Viewer + Files | Open supported images from microSD; a dedicated gallery view can follow |
| Settings | Existing Tactility settings apps | Display, Wi-Fi, date/time, language, and system settings |
| Camera | New built-in NNOS app + wired SPI master module | Live QQVGA preview, JPEG decoding, still-photo capture to microSD; video recording remains pending |
| System Monitor | Planned NNOS app | Heap, CPU, storage, camera transport and FPS diagnostics |
| Browser / Search | Planned lightweight network apps | Online content; not a desktop browser |

The App Center is the downloadable-app plane. Camera traffic is separate: it uses the wired SPI cable and does not depend on Wi-Fi. Wi-Fi remains available on the main ESP32 for App Center catalogues and other online apps.

The 160×128 display and classic ESP32 RAM budget require compact app interfaces and bounded allocations. Large web pages, Android APKs, desktop applications, and arbitrary Linux binaries are not supported. App packages must be built for the exact NNOS/Tactility SDK and ESP32 ABI.

A future NNOS-branded App Center can wrap or reskin the existing App Hub UI, but it should continue using `app_hub_*` APIs and the native repository/catalogue format rather than creating a parallel installer.
