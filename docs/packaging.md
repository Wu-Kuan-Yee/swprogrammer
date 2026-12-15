# Building and packaging

This document describes how to build and package SWProgrammer for desktop
platforms, Android, iOS/iPadOS, HarmonyOS NEXT and the Web, and how the GitHub
Actions workflows and release signing fit in. For the support tiers, capability
matrix and hardware/permission notes, see
[platform-support.md](platform-support.md).

> **Status honesty.** The macOS desktop path and the Android release (unsigned)
> APK were exercised on a development host; most other targets are configured
> and CI-targeted but have **not** been built here. The
> [verification record](#verification-record) lists exactly what was run and
> what remains expected. The CI workflows in `.github/workflows/` have not been
> executed as part of the work that added them.

## Repository layout

| Path | Responsibility |
| --- | --- |
| `cmake/SWPPlatform.cmake` | Target-level packaging hooks, included by `src/CMakeLists.txt` before `qt_finalize_executable()`: Android manifest/name/icon/version, iOS plist/launch screen/assets, macOS bundle metadata and deployment target, Windows resources, HarmonyOS target properties, WebAssembly options |
| `cmake/SWPInstall.cmake` | Desktop install rules (desktop entry, AppStream, hicolor icons, docs, license, examples) and CPack configuration; included by the root `CMakeLists.txt` before `include(CPack)` |
| `packaging/` | Per-platform metadata and templates (see [packaging/README.md](../packaging/README.md)) |
| `scripts/` | Build/package scripts (`build-desktop.sh`, `package-macos.sh`, `package-linux.sh`, `package-windows.ps1`, `build-android.sh`, `build-ios.sh`, `build-harmony.sh`, `build-web.sh`), shared helpers in `scripts/lib/common.sh`, plus project tooling |
| `.github/workflows/` | `ci.yml` (desktop matrix), `mobile.yml` (Android/iOS/Web), `harmonyos.yml` (self-hosted), `freebsd.yml` (best-effort VM) |
| `resources/icons/` | Generated icon assets; source of truth for all platforms |
| `examples/firmware/` | Synthetic example firmware installed with docs and used in tests |

`CMakePresets.json` provides `debug`, `release` and `package` presets for a
plain desktop build. Platform packaging scripts configure their own build
directories (`build/macos-package`, `build/android`, `build/ios`, …) so presets
and packaging never fight over one tree.

## Prerequisites

Minimum and verified toolchain versions:

| Component | Requirement | Notes |
| --- | --- | --- |
| Qt | **6.8 LTS minimum**; 6.12 supported | Qt 6.8: macOS 12+, iOS 16+, Android API 28–35, NDK 26.1/27.2, JDK 17, Emscripten 3.1.56. Qt 6.12: macOS 14.4+, iOS 18+, Android API 28–37, NDK r30, JDK 21, Emscripten 5.0.5, HarmonyOS technology preview. Verified desktop build: Qt 6.12.1. |
| CMake | 3.22+ (project minimum); **3.25+** for Qt 6.12 kits | Verified with CMake 4.5.1 |
| Compiler | C++20: Apple Clang, GCC 11+, MSVC 2022+ | Qt 6.12 Windows: MSVC 2022/2026 or MinGW-w64 15.1 |
| Ninja | Recommended | Scripts fall back to CMake's default generator when absent (except iOS, which requires the Xcode generator) |
| Python | 3.9+ | `packaging/web/serve.py`, `build-web.sh` assembly, `scripts/check-translations.py`, `generate-icons.py` |
| Qt modules | Core, Gui, Qml, Quick, QuickControls2, QuickLayouts, QuickDialogs2, QuickShapes, Concurrent; optional SerialPort, LinguistTools, Test | `find_package(Qt6 6.8 REQUIRED ...)`; SerialPort degrades gracefully when absent; translation catalogs are embedded by `cmake/SWPTranslations.cmake`, which resolves `lrelease` from Qt6::LinguistTools, the host Qt (`QT_HOST_PATH`), or `PATH` and falls back to English strings if no `lrelease` is available |

Platform-specific prerequisites are listed in each section below.

## Application identity, versions and icons

| Item | Default | Override |
| --- | --- | --- |
| Application / bundle ID | `io.swprogrammer.app` | `-DSWP_APP_ID=...` |
| Display name | `SWProgrammer` | `-DSWP_APP_NAME=...` |
| Version | `PROJECT_VERSION` in root `CMakeLists.txt` (`0.1.0`) | edit `project(... VERSION ...)` |
| Android `versionCode` | `100` for `0.1.0` (`major*10000 + minor*100 + patch`) | `-DSWP_ANDROID_VERSION_CODE=...` |
| HarmonyOS `versionCode` | same formula | `-DSWP_HARMONYOS_VERSION_CODE=...` |
| Linux desktop/AppStream/icon ID | `io.swprogrammer.SWProgrammer` | edit `SWP_LINUX_DESKTOP_ID` in `cmake/SWPInstall.cmake` and `setDesktopFileName()` in `src/main.cpp` |
| Copyright | `Copyright (c) 2026 SWProgrammer contributors` | `-DSWP_APP_COPYRIGHT=...` |

Icons are generated from `resources/icons/appicon.svg` by
`scripts/generate-icons.py` (see `resources/icons/README.md`). Platform copies:

- Windows: `resources/icons/appicon.ico` embedded by `packaging/windows/swprogrammer.rc`.
- macOS: `resources/icons/appicon.icns` copied into the bundle by CMake.
- Linux: `resources/icons/linux/swprogrammer-*.png` and `appicon.svg` installed to hicolor by `cmake/SWPInstall.cmake`.
- Android: `packaging/android/res/` (copy of `resources/icons/android/`).
- iOS: `packaging/ios/Assets.xcassets/AppIcon.appiconset/` (copy of `resources/icons/ios/AppIcon.appiconset/`).
- HarmonyOS: `resources/icons/harmony/icon.png` via `QT_HARMONYOS_APP_ICON`.
- Web: `packaging/web/icons/` (PWA icons copied from `resources/icons/appicon-*.png`).

Keep the Android/iOS copies in sync when the artwork changes.

## Build options

### CMake options and cache variables

| Variable | Default | Purpose |
| --- | --- | --- |
| `SWP_BUILD_TESTS` | `ON` | Build and register the Qt Test suite |
| `SWP_ENABLE_SERIAL_PORT` | `ON` | Use `Qt6::SerialPort` when found; otherwise serial backends are compiled out |
| `SWP_ENABLE_TRANSLATIONS` | `ON` | Embed compiled `i18n/*.ts` catalogs via `cmake/SWPTranslations.cmake` (host `lrelease` resolved from LinguistTools, `QT_HOST_PATH`, or `PATH`) |
| `SWP_APP_ID`, `SWP_APP_NAME`, `SWP_APP_VENDOR`, `SWP_APP_DESCRIPTION`, `SWP_APP_COPYRIGHT` | see above | Platform metadata |
| `SWP_MACOS_DEPLOYMENT_TARGET` | empty (auto) | Minimum macOS version; see [macOS](#macos) |
| `SWP_MACOS_ENTITLEMENTS` | empty | Optional entitlements plist path |
| `SWP_ANDROID_PACKAGE_SOURCE_DIR` | `packaging/android` | Android manifest/res overlay |
| `SWP_ANDROID_MIN_SDK_VERSION` / `_TARGET_` / `_COMPILE_SDK_VERSION` | empty (Qt defaults) | Android SDK levels |
| `SWP_ANDROID_ABIS` | empty | Target ABIs for this executable (Qt `QT_ANDROID_ABIS` target property); empty = kit ABI |
| `SWP_ANDROID_VERSION_CODE` | `100` | Android versionCode |
| `SWP_IOS_DEVICE_FAMILY` | `1,2` | iPhone + iPad |
| `SWP_HARMONYOS_TARGET_ARCHS` | empty (kit `OHOS_ARCH`) | HarmonyOS ABI(s) |
| `SWP_HARMONYOS_*_SDK_VERSION`, `SWP_HARMONYOS_ABILITY_ORIENTATION`, `SWP_HARMONYOS_PACKAGE_SOURCE_DIR`, `SWP_HARMONYOS_APP_ICON` | see `packaging/harmony/README.md` | HarmonyOS manifest metadata |
| `SWP_WASM_MULTITHREADED` | `OFF` | Hint for threaded Qt wasm kits (serve with COOP/COEP) |
| `SWP_WASM_INITIAL_MEMORY`, `SWP_WASM_MAXIMUM_MEMORY` | empty (Qt defaults) | WebAssembly memory sizing |
| `SWP_CPACK_GENERATORS` | auto | Override CPack generators (e.g. `"TGZ;DEB"`) |
| `SWP_DEB_DEPENDS`, `SWP_DEB_RECOMMENDS`, `SWP_RPM_REQUIRES` | empty | Extra Debian/RPM dependency metadata |
| `SWP_PACKAGE_CONTACT` | SWProgrammer contributors | DEB maintainer / package contact |

### Script environment

All scripts accept `--help`, resolve the repository root relative to
themselves, accept `QT_ROOT` / `QT_ROOT_DIR` / `QTDIR` (or a `--qt-prefix`
flag), use `JOBS` for parallel builds, and never hard-code host paths.

## Desktop builds

```sh
# Configure, build and run tests (Release)
scripts/build-desktop.sh --build-type Release --build-dir build/desktop

# Debug with install into a temporary prefix
scripts/build-desktop.sh --build-type Debug --install --prefix /tmp/swp-install

# Plain CMake equivalents
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
cmake --install build/release --prefix /tmp/swp-install
```

`CMAKE_PREFIX_PATH` (or `--qt-prefix`) selects the Qt installation; when Qt is
on `PATH` (for example from a Qt installer or `qt-cmake` kit), CMake usually
finds it without extra flags. On Linux, system Qt 6 packages are supported
when they are 6.8 or newer (Qt 6.8 is the minimum; many distributions still
ship older Qt 6). Use the Qt Online Installer or aqtinstall for a current Qt.

Tests run headless on Linux with `QT_QPA_PLATFORM=offscreen`; CI sets this.

## Platform packaging

### macOS

**Prerequisites:** macOS 12+ host (Qt 6.12: macOS 14.4+), Xcode command line
tools (`codesign`, `otool`, `ditto`, `hdiutil`, `lipo`), Ninja, a Qt for macOS
installation (`macdeployqt` in `$QT_ROOT/bin` or on `PATH`).

```sh
scripts/package-macos.sh                       # ad-hoc signed app + ZIP + DMG
scripts/package-macos.sh --identity "Developer ID Application: Example (TEAMID)" \
    --entitlements packaging/macos/SWProgrammer.entitlements
scripts/package-macos.sh --no-dmg              # ZIP only
```

The script builds Release, runs `macdeployqt` with `-qmldir=src/qml` (deploying
Qt frameworks, plugins and QML imports), installs into a staging tree (adding
docs to `Contents/Resources/doc`), re-signs the staged bundle so the code
signature covers the added docs, verifies the signature and linked-library
paths, and creates `SWProgrammer-<version>-macOS-<arch>.zip` and `.dmg` in
`dist/macos/` with `SHA256SUMS`.

**Bundle metadata** is defined in `packaging/macos/Info.plist` (`NSHighResolutionCapable`,
`LSApplicationCategoryType=public.app-category.developer-tools`,
`LSMinimumSystemVersion`, `NSHumanReadableCopyright`, icon `appicon.icns`,
bundle ID `io.swprogrammer.app`). App Sandbox is not enabled by default;
`packaging/macos/SWProgrammer.entitlements` is an optional starting point for
hardened-runtime or sandboxed builds (see `packaging/macos/README.md`).

**Minimum macOS version.** `cmake/SWPPlatform.cmake` sets
`CMAKE_OSX_DEPLOYMENT_TARGET` when unset: Qt's documented minimum (Qt 6.8 →
12.0, Qt 6.12 → 14.4) raised to the highest `minos` recorded in the linked Qt
binaries. On official Qt this is Qt's minimum; on package-manager Qt builds
with modules compiled for a newer macOS it avoids linker warnings and keeps
`LSMinimumSystemVersion` truthful. Override with
`--deployment-target <ver>` or `-DCMAKE_OSX_DEPLOYMENT_TARGET=<ver>`.

**Signing and notarization.** Default is ad-hoc signing (`codesign --sign -`),
which runs locally on Apple Silicon but is not distributable. For distribution
use a Developer ID Application identity (hardened runtime; `MACOS_TIMESTAMP=1`
adds a secure timestamp). Notarization is intentionally manual:

```sh
xcrun notarytool store-credentials SWP-Notary --apple-id <apple-id> --team-id <team-id> --password <app-specific-password>
xcrun notarytool submit dist/macos/SWProgrammer-0.1.0-macOS-arm64.zip --keychain-profile SWP-Notary --wait
xcrun stapler staple dist/macos/SWProgrammer-0.1.0-macOS-arm64.dmg
```

Keep notarization credentials in the keychain or CI secrets; never in the
repository.

**Homebrew/package-manager Qt caveat.** Homebrew's shared QML directory includes
optional Qt addons (Qt3D, Pdf, VirtualKeyboard, Timeline, …). Because the app
imports `QtQuick`, `macdeployqt` copies the whole `QtQuick` QML module and logs
rpath errors for those unused addons; the deployed bundle is larger than one
built against official Qt. `package-macos.sh` reports the count and writes the
full log to `<build-dir>/macdeployqt.log`. The app itself starts and runs (the
unused plugins are never loaded). Use official Qt or a minimal Qt build for a
lean, warning-free bundle.

**CPack on macOS.** `cmake/SWPInstall.cmake` configures CPack generators
`DragNDrop;TGZ;ZIP` when `hdiutil` exists. `cpack -G DragNDrop` copies the
installed bundle (docs included) into a DMG, so it is valid for development
packages; for release distribution prefer `package-macos.sh`, which signs the
bundle after docs are installed. `cpack -G TGZ` and `-G ZIP` work without
`hdiutil`.

### Linux and other desktop Unix

**Prerequisites:** Linux (x86_64 or arm64), GCC 11+ or Clang, CMake 3.22+
(3.25+ for Qt 6.12), Ninja, Qt 6.8+ (`qtbase`, `qtdeclarative`, `qtsvg`,
`qttools`, `qttranslations`, and `qtserialport` for UART flashing). Distribution
Qt 6.8+ packages work when available; otherwise install Qt with the online
installer/aqtinstall.

```sh
scripts/package-linux.sh                      # TGZ + DEB/RPM when tools exist
scripts/package-linux.sh --generators "TGZ"
scripts/package-linux.sh --deb-depends "qml6-module-qtquick,qml6-module-qtquick-controls,qml6-module-qtquick-layouts,qml6-module-qtquick-shapes"
scripts/package-linux.sh --appimage           # optional, best-effort
```

Install rules (`cmake/SWPInstall.cmake`) place `bin/swprogrammer`, the
desktop entry, AppStream metainfo, hicolor icons (`io.swprogrammer.SWProgrammer`),
docs/license/examples in `share/doc/SWProgrammer/`. No build-host paths are
baked into installed files.

CPack generators are enabled only when their tools exist:

- `TGZ` — always; `SWProgrammer-<version>-Linux-<arch>.tar.gz`.
- `DEB` — needs `dpkg-deb`; uses `dpkg-shlibdeps` when available. Add QML runtime
  module packages with `--deb-depends` (see `packaging/linux/README.md` for the
  Debian/Ubuntu names). Build on the target distribution with distribution Qt
  for meaningful dependency metadata; CI's aqt Qt cannot provide that, so CI
  produces only the TGZ.
- `RPM` — needs `rpmbuild`; add QML packages with `--rpm-requires` and build on
  the target distribution.
- AppImage — best-effort via `linuxdeploy` + `linuxdeploy-plugin-qt`; requires
  `QMAKE` pointing at the Qt used for the build; not exercised in this
  workspace.

`package-linux.sh` validates the installed desktop file
(`desktop-file-validate`) and AppStream metadata (`appstreamcli validate`) when
those tools are present; both checks are advisory. The metainfo file is written
to AppStream 1.0 rules (`metadata_license` MIT, `project_license` MIT,
`launchable`, developer, categories, release).

**Permissions:** UART device nodes need the user in `dialout` (Debian/Ubuntu/
Fedora/openSUSE) or `uucp` (Arch); verify with `ls -l /dev/ttyACM0` or
`/dev/ttyUSB0`. UF2 volumes are mounted by the desktop automounter; OpenOCD
requires its udev rules. See `packaging/linux/README.md`.

### Windows

**Prerequisites:** Windows 10 (1809+) or 11; Visual Studio 2022/2026 or
MinGW-w64; CMake 3.22+ (3.25+ for Qt 6.12; MSVC recommended); Ninja or the
Visual Studio generator; Qt for Windows (MSVC 2022 64-bit or MinGW) with
`windeployqt.exe`; NSIS 3 only if an installer is wanted.

```powershell
# From a Developer/Native Tools shell (MSVC environment loaded)
./scripts/package-windows.ps1 -QtPrefix "C:\Qt\6.8.3\msvc2022_64"
# CI-style reuse of an existing build
./scripts/package-windows.ps1 -BuildDir build\ci -SkipBuild -QtPrefix $env:QT_ROOT_DIR -NoInstaller
```

The script configures/builds Release, installs to `<build>\stage`, runs
`windeployqt --compiler-runtime --qmldir src\qml --dir stage\bin`, checks the
deployed runtime, creates a ZIP and (when `makensis` is on `PATH`) an NSIS
installer from `packaging/windows/installer.nsi`, writes `SHA256SUMS`.

- **Resources:** `packaging/windows/swprogrammer.rc` embeds
  `resources/icons/appicon.ico`, `packaging/windows/swprogrammer.exe.manifest`
  and a `VERSIONINFO` block whose version values come from the generated
  `swp_version.h` (written by `SWPPlatform.cmake` from `PROJECT_VERSION`). The
  manifest declares
  PerMonitorV2 DPI awareness, Windows 10/11 compatibility, long paths and
  `asInvoker` (no elevation).
- **Runtime:** `windeployqt --compiler-runtime` copies Qt DLLs, the `qwindows`
  platform plugin, QML imports and the MSVC runtime, so no separate VC++
  redistributable install is required.
- **Installer:** per-user NSIS installer (`%LOCALAPPDATA%\Programs\SWProgrammer`,
  no UAC), Start Menu shortcuts, optional desktop shortcut, HKCU uninstall
  entry; settings/history in `%APPDATA%` are kept on uninstall.
- **Signing:** not automated. Sign the executable/ZIP contents and the
  installer with `signtool` and a certificate from a secret store or hardware
  token; never commit certificates.
- **CPack:** Windows configures only the `ZIP` generator for the raw install
  tree; it does not run `windeployqt`, so use `package-windows.ps1` for
  distributable artifacts.

### BSD and Solaris/illumos

The install rules and CPack configuration are portable to desktop Unix. On
FreeBSD, install Qt 6 from packages and build with `-DCMAKE_PREFIX_PATH=/usr/local`:

```sh
pkg install cmake ninja pkgconf qt6-base qt6-declarative qt6-svg qt6-tools qt6-translations qt6-serialport
cmake -S . -B build/freebsd -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/usr/local
cmake --build build/freebsd
ctest --test-dir build/freebsd --output-on-failure
cmake --install build/freebsd --prefix /tmp/swp-install
cpack --config build/freebsd/CPackConfig.cmake -G TGZ -B dist/freebsd
```

`.github/workflows/freebsd.yml` runs this inside a FreeBSD 14 VM
(`vmactions/freebsd-vm@v1`), best-effort (`continue-on-error: true`) because
package availability changes between quarterly releases. Serial devices are
`/dev/cuaU*`/`/dev/ttyU*`, typically requiring `dialout` group membership.
Solaris/illumos is community/unsupported by Qt 6; see
[platform-support.md](platform-support.md).

### Android

**Prerequisites:**

| Qt release | JDK | NDK | Android SDK | Gradle / AGP |
| --- | --- | --- | --- | --- |
| Qt 6.8.x | 17+ | 26.1.10909125 (or 27.2.12479018) | API 35 platform + build-tools 35.0.0 | 8.x / 8.7 |
| Qt 6.12.x | 21 | r30 (30.0.15729638) | API 36+ platform + matching build-tools | 9.5.1 / 9.2.1 |

You need a Qt for Android kit (`android_arm64_v8a`, optional additional ABIs),
the Android SDK command-line tools/packages, the matching NDK, a JDK, and
`QT_HOST_PATH` if the kit does not bundle host tools. The Android build is
driven by Qt's own toolchain and Gradle; SWProgrammer only supplies the
manifest overlay and CMake properties.

```sh
export ANDROID_SDK_ROOT="$HOME/Android/Sdk"
export ANDROID_NDK_ROOT="$ANDROID_SDK_ROOT/ndk/26.1.10909125"
export JAVA_HOME=/path/to/jdk17
export QT_ROOT="$HOME/Qt/6.8.3/android_arm64_v8a"

scripts/build-android.sh --debug     # debug-signed APK
scripts/build-android.sh --release   # unsigned unless keystore env is set
scripts/build-android.sh --release --aab
```

`build-android.sh` configures with the kit's `qt-cmake` (or `cmake` +
`lib/cmake/Qt6/qt.toolchain.cmake` with `--toolchain-file`), builds the global
`apk`/`aab` target (which runs `androiddeployqt` and Gradle), inspects the
resulting APK with `aapt2 dump badging` when available, copies the artifact to
`dist/android/` as
`SWProgrammer-<version>-Android-<abi>-<debug|release>[-unsigned].apk` and writes
`SHA256SUMS`. Output paths without copying:
`build/android/src/android-build/swprogrammer.apk` (APK) and
`build/android/src/android-build/build/outputs/` (raw Gradle outputs; AABs under
`.../bundle/`).

**Manifest overlay.** `packaging/android/AndroidManifest.xml` is based on Qt
6.12's template and is overlaid by `androiddeployqt`; see
`packaging/android/README.md`. Key points:

- Qt placeholder markers for app name, version, icon, library name and package
  are substituted from the `QT_ANDROID_*` target properties set in
  `cmake/SWPPlatform.cmake`.
- The `<!-- %%INSERT_PERMISSIONS -->` and `<!-- %%INSERT_FEATURES -->`
  placeholder comments are intentionally **not** present: with them,
  androiddeployqt injects `INTERNET`, `ACCESS_NETWORK_STATE` and
  `WRITE_EXTERNAL_STORAGE` from Qt module metadata. SWProgrammer requests **no
  permissions**; hardware features are declared explicitly (OpenGL ES 2.0
  required; USB host and touchscreen optional).
- XML comments must not contain `--`; a strict parser in androiddeployqt fails
  the build if they do.
- `res/values/strings.xml` keeps `app_name` in sync; adaptive icons come from
  `packaging/android/res/mipmap-anydpi-v26/` and `mipmap-*`.

**Signing.** Release signing uses Qt's standard variables and is never stored
in the repository:

```sh
QT_ANDROID_KEYSTORE_PATH=/secure/release.jks \
QT_ANDROID_KEYSTORE_ALIAS=swprogrammer \
QT_ANDROID_KEYSTORE_STORE_PASS=... \
QT_ANDROID_KEYSTORE_KEY_PASS=... \
scripts/build-android.sh --release
```

The script enables `QT_ANDROID_SIGN_APK`/`QT_ANDROID_SIGN_AAB` and
`androiddeployqt` reads the passwords from the environment. Without them, a
release build produces an **unsigned** APK that must be signed with
`apksigner` before distribution. Debug builds are debug-key signed by Gradle.

**Multi-ABI.** Install Qt kits for each ABI and pass `--all-abis` (Qt's
`QT_ANDROID_BUILD_ALL_ABIS`, which discovers sibling kits under the same Qt
version) or `--abis "arm64-v8a;x86_64"` (`QT_ANDROID_ABIS`). The ABI of the kit's
`qt-cmake` is always included by Qt.

**Capabilities.** In the verified local build (Qt 6.12.1, no QtSerialPort
module) the APK contains the **simulator and firmware inspection** only. Qt
SerialPort on Android can only open `/dev` nodes and cannot reach USB-OTG
adapters; UF2 volumes cannot be mounted and OpenOCD cannot be spawned. Firmware
files are imported through the system document picker; history/settings live in
app-private storage.

**Local verification (Qt 6.12.1).** A release APK was built with Qt 6.12.1
`android_arm64_v8a` (release, unsigned), NDK 30.0.15729638, JDK 21, Gradle
9.5.1, compileSdk `android-36` (Qt 6.12 targetSdk 37). `scripts/build-android.sh
--release` was run end-to-end against that kit: it configured, built target
`apk`, inspected the result with `aapt2`, and copied a 69.8 MB (66.6 MiB) APK to
`dist/android/` (68.7 MB before translation catalogs were embedded). The Android
configure printed `Embedding 31 translation catalog(s) into 'swprogrammer' using
<host Qt>/bin/lrelease`, resolving `lrelease` from the host Qt passed as
`--host-qt`/`QT_HOST_PATH` because the Android kit has no Qt LinguistTools.
`aapt2 dump badging` reports package `io.swprogrammer.app`, versionCode 100,
minSdk 28, targetSdk 37, compileSdk 36 and arm64-v8a. The
generated `AndroidManifest.xml` has no `<uses-permission>` entries; the final
Gradle-merged manifest contains only AndroidX's app-scoped signature permission
`io.swprogrammer.app.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION` (not a platform
permission). The APK is unsigned because Gradle ran `assembleRelease` without a
keystore. The build directory must be a real path, not a symlinked `/tmp` path,
and `GRADLE_USER_HOME` must be writable with the Gradle 9.5.1 distribution
already cached (or network access to services.gradle.org); in the sandboxed
session the wrapper download timed out until an existing Gradle cache was used.
CI uses Qt 6.8.3 with JDK 17 and NDK 26.1.10909125 instead; that path is
configured but not yet executed.

**Troubleshooting:** manifest XML error → remove `--` from comments; Gradle
cache permission error → set `GRADLE_USER_HOME`; Java/NDK mismatch → check the
table above; missing Gradle wrapper → Qt's `androiddeployqt` uses the Gradle
wrapper bundled in its template; `sdkmanager` licenses must be accepted.

### iOS and iPadOS

**Prerequisites:** macOS with Xcode 15+ (Qt 6.8) or Xcode 16+ (Qt 6.12), command
line tools selected (`xcode-select`), a Qt for iOS kit (`--qt-prefix`, e.g.
`.../6.8.3/ios`), and a `QT_HOST_PATH` if the kit requires a separate host Qt
(install-qt-action sets this automatically). For signed IPAs: an Apple
Developer account, a team ID and signing assets in Xcode.

Pass `--host-qt <host Qt>` (or set `QT_HOST_PATH`) when the iOS kit does not
ship host tools: it is used for `moc`/`rcc`/`qmlimportscanner` and, via
`cmake/SWPTranslations.cmake`, host `lrelease` so the 31 translation catalogs
are embedded.

```sh
scripts/build-ios.sh --mode unsigned --qt-prefix "$IOS_QT_ROOT"   # CI: no credentials
scripts/build-ios.sh --mode ipa --qt-prefix "$IOS_QT_ROOT" \
    --team-id TEAMID1234 --export-method release-testing --allow-provisioning-updates
scripts/build-ios.sh --mode simulator --qt-prefix "$IOS_QT_ROOT"
```

The script configures with the Xcode generator, builds and archives with
`xcodebuild` (build before archive to work around CMake's iOS archiving issue),
and produces in `dist/ios/`:

- `SWProgrammer-<version>-iOS-unsigned.xcarchive.zip` — unsigned device
  archive for CI/compile verification (no IPA);
- `SWProgrammer-<version>-iOS.ipa` — signed archive exported with
  `-exportArchive` and an `ExportOptions.plist`;
- `SWProgrammer-<version>-iOS-simulator.zip` — simulator `.app` (Qt simulator
  libraries are x86_64; Apple Silicon may need Rosetta and the universal iOS
  platform component).

**Bundle configuration** (`packaging/ios/`): bundle `io.swprogrammer.app`, name
`SWProgrammer`, version `PROJECT_VERSION`, universal iPhone/iPad device family,
portrait + landscape on iPhone and all four orientations on iPad, launch
screen `LaunchScreen.storyboard`, asset-catalog icon set `AppIcon`,
`UIFileSharingEnabled` + `LSSupportsOpeningDocumentsInPlace` for firmware
import, `ITSAppUsesNonExemptEncryption=false`. Minimum iOS follows Qt's kit
default (Qt 6.8 → iOS 16, Qt 6.12 → iOS 18); raise it with
`--deployment-target`. `packaging/ios/ExportOptions.plist` is a placeholder
template: `build-ios.sh` fills `method` and `teamID` from
`--export-method`/`--team-id`, or pass a complete plist with
`--export-options` (e.g. for manual provisioning profiles). No team IDs or
profiles are stored in the repository.

**Capabilities.** iOS builds provide the simulator and firmware inspection only:
no serial/UART, no UF2 volumes, no OpenOCD. Firmware is imported via the Files
picker; history/settings stay in the app sandbox.

**Verification.** `Info.plist`/`ExportOptions.plist` pass `plutil -lint` and
`LaunchScreen.storyboard` compiles with `xcrun ibtool`. The archive/IPA/simulator
build is **not verified** (no Qt for iOS kit was installed here); CI builds an
unsigned archive with Qt 6.8.3.

### HarmonyOS NEXT (HAP)

Qt for HarmonyOS is a **technology preview** (Qt 6.12, Linux host). The
packaging contract is documented in
[packaging/harmony/README.md](../packaging/harmony/README.md) and the signing
environment in `packaging/harmony/harmony.env.example`.

```sh
export QT_ROOT="$HOME/Qt/6.12.1/harmonyos_arm64_v8a"
export QT_HOST_PATH="$HOME/Qt/6.12.1/gcc_64"
export OHOS_SDK_ROOT=/path/to/openharmony/sdk
export QT_HARMONYOS_HVIGOR=/path/to/command-line-tools/bin/hvigorw

scripts/build-harmony.sh --release --arch arm64-v8a
scripts/build-harmony.sh --project-only    # generate DevEco Studio project only
```

`cmake/SWPPlatform.cmake` sets `QT_HARMONYOS_APP_NAME`,
`QT_HARMONYOS_APP_BUNDLE_NAME` (`io.swprogrammer.app`), label, vendor, version,
version code, icon, module description, device types (`phone;tablet;2in1`),
ability orientation (`auto_rotation`), target arch and optional SDK versions.
Qt 6.12's HarmonyOS finalizer writes
`<build>/src/swprogrammer-harmony-deployment-settings.json` and creates the
`swprogrammer_make_hap` target; `build-harmony.sh` builds the application
library (`libswprogrammer.so`), then invokes `harmonydeployqt` directly with
`--release`/`--hvigor`/`--no-build` as needed. HarmonyOS uses Qt's installed
DevEco template: `harmonydeployqt` replaces the template when
`QT_HARMONYOS_PACKAGE_SOURCE_DIR` is set, so a custom template must be a
complete copy (see `packaging/harmony/README.md`).

`--host-qt` / `QT_HOST_PATH` supplies `harmonydeployqt` and host tools such as
`lrelease`; it is passed to CMake so the translation catalogs are embedded in
the HAP.

The script validates the generated `AppScope/app.json5` bundle name,
`module.json5` ability/devices, `QtAppConstants.ets` library name, ABI filters,
`build-profile.json5` and icon placement before copying the HAP to
`dist/harmony/` as
`SWProgrammer-<version>-HarmonyOS-<arch>-<signed|unsigned>.hap`. HAP output
normally lives at
`<build>/src/harmonyos-build-swprogrammer/entry/build/default/outputs/default/entry-default-unsigned.hap`
(and `-signed.hap` when signing is configured).

**Signing.** Provide `QT_HARMONYOS_SIGNING_CERT_PATH`,
`QT_HARMONYOS_SIGNING_PROFILE`, `QT_HARMONYOS_SIGNING_STORE_FILE`,
`QT_HARMONYOS_SIGNING_KEY_ALIAS`, and either both encrypted passwords
(`QT_HARMONYOS_SIGNING_KEY_PASSWORD`/`..._STORE_PASSWORD`) or both plain
passwords (`QT_HARMONYOS_SIGNING_PLAIN_KEY_PASSWORD`/`..._PLAIN_STORE_PASSWORD`).
`build-harmony.sh` checks completeness and never prints values; without them the
HAP is unsigned. `--require-sign` fails if they are missing. DevEco Studio can
also open the generated project for signing and on-device debugging; `hdc` is
only needed for `--install`.

**CI.** `.github/workflows/harmonyos.yml` runs on a self-hosted Linux runner
labeled `harmonyos` (workflow_dispatch, optional signed build from
`HARMONYOS_SIGNING_*` secrets written to `$RUNNER_TEMP` and removed afterwards).
Standard GitHub-hosted runners cannot run this job.

**Verification.** Not built in this workspace (no HarmonyOS SDK/hvigor/Qt
HarmonyOS kit). Target properties and deployment flow were derived from the
installed Qt 6.12 `harmonydeployqt`/`Qt6HarmonyOSMacros.cmake` and the Qt 6.12
documentation. Treat the first real build as the verification step; the script's
generated-project checks are designed to fail loudly on metadata mismatches.

### WebAssembly

**Prerequisites:** a Qt for WebAssembly kit (`wasm_singlethread` or
`wasm_multithread`) and the matching Emscripten version (Qt 6.8 → 3.1.56,
Qt 6.12 → 5.0.5).

Pass `--host-qt <host Qt>` or set `QT_HOST_PATH` if the wasm kit does not
provide host tools; the host Qt supplies host `rcc`/`qmlimportscanner` and
`lrelease` for embedding the translation catalogs.

```sh
source "$EMSDK/emsdk_env.sh"
scripts/build-web.sh --qt-prefix "$HOME/Qt/6.8.3/wasm_singlethread" \
    --build-dir build/web --dist-dir dist/web
python3 packaging/web/serve.py dist/web            # http://localhost:8080
# threaded Qt build:
scripts/build-web.sh --qt-prefix "$HOME/Qt/6.8.3/wasm_multithread" --multithreaded --serve
```

`build-web.sh` configures with the kit's `qt-cmake` (Ninja), builds
`swprogrammer` (producing `swprogrammer.js`, `swprogrammer.wasm`,
`swprogrammer.html`, `qtloader.js`), then assembles `dist/web/`:

- `index.html` — branded shell from `packaging/web/index.html`; loads
  `swprogrammer.js` + `qtloader.js` and passes `#screen` to `qtLoad()` with
  `entryFunction: window.swprogrammer_entry`;
- `swprogrammer.js`, `swprogrammer.wasm`, `qtloader.js`;
- `manifest.webmanifest`, `icons/` (PWA/favicon/apple-touch);
- `qt_plugins.json` + `qt_qml_imports.json` and a preload list only when Qt was
  built as a shared wasm library (Qt's default wasm builds are static);
- `SHA256SUMS`.

`packaging/web/serve.py` is a dependency-free static server with correct
`application/wasm`/`application/manifest+json` MIME types, `no-store` caching
and optional COOP/COEP headers (`--threads`). For threaded builds every response
must carry `Cross-Origin-Opener-Policy: same-origin` and
`Cross-Origin-Embedder-Policy: require-corp`; browsers only expose
`SharedArrayBuffer` in a secure context (HTTPS or `http://localhost`). For
production, serve over HTTPS, set the wasm MIME type, enable gzip/brotli for
`.wasm`, and configure COOP/COEP on the CDN/web server if using a threaded
build. PWA manifest/icons are included; a service worker is intentionally not
provided.

**Capabilities.** Browser builds provide the simulator and firmware inspection
only: no WebSerial/USB, no UF2 volume mounting, no OpenOCD process execution.
Firmware import uses the browser file picker; history/settings persistence
across reloads is not guaranteed; large images are bounded by wasm memory
settings. Supported browsers follow Qt for WebAssembly (current Chrome, Edge,
Firefox, Safari; WebGL 2 recommended).

**Verification.** Not built in this workspace (no Qt wasm kit/Emscripten).
`serve.py` was exercised against a placeholder bundle (MIME types, COOP/COEP
headers, 404/error handling); `build-web.sh` follows Qt 6.8/6.12 wasm output
layout and is targeted by `.github/workflows/mobile.yml` (Qt 6.8.3 + Emscripten
3.1.56, single-threaded).

### Embedded Linux (Yocto, Buildroot, Boot to Qt)

SWProgrammer is a normal Qt 6/CMake application and cross-compiles with any Qt
6.8+ embedded Linux SDK. Typical flow:

```sh
# Using an SDK generated by Yocto/Buildroot/Boot to Qt
source /path/to/sdk/environment-setup-<arch>
cmake -S . -B build/embedded -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DSWP_BUILD_TESTS=OFF
cmake --build build/embedded --target swprogrammer
cmake --install build/embedded --prefix /path/to/rootfs/usr   # or DESTDIR staging
```

- `qt-cmake` from the SDK or the environment's `CMAKE_TOOLCHAIN_FILE` locates
  target Qt; a host Qt of the same version may be required for `moc`, `rcc`,
  `lrelease` and `qmlimportscanner` (`QT_HOST_PATH`).
- QtSerialPort must be present in the sysroot for UART bootloader flashing;
  `SWP_HAS_SERIALPORT` is defined automatically when `Qt6::SerialPort` is found.
- Serial devices are `/dev/ttyS*`/`/dev/ttyACM*`/`/dev/ttyUSB*`; run under a user
  with access or add a udev rule. UF2 needs the bootloader volume mounted (and
  requires FAT support + a mount helper). OpenOCD must be installed in the image
  if the OpenOCD backend is wanted.
- For a display-less or kiosk image, launch with the appropriate QPA platform
  (`eglfs`, `linuxfb`, `wayland`, `vnc`) and a systemd unit/wrapper; the app
  writes settings/history under `QStandardPaths::AppDataLocation`
  (`~/.local/share/SWProgrammer` by default).
- Desktop integration files (`.desktop`, AppStream, icons) are installed by the
  same rules; a minimal image can omit `share/applications`/`share/icons`.
- Yocto recipes should inherit `cmake`/`qt6-cmake` and package `swprogrammer`
  plus the QML runtime modules; Buildroot needs `qt6base`, `qt6declarative`,
  `qt6quickcontrols2` (or Qt 6.8+ `qt6declarative` bundle), `qt6serialport`
  optional, and the QML modules used by the app. Sample recipes are not
  included; the install tree is standard and suitable for either build system.

**Verification.** Not cross-compiled in this workspace; the same CMake project
and install rules are used for desktop Linux, which were exercised on macOS
only for the install/bundle layout, so treat embedded builds as expected and
validate on the target image.

## CI workflows

All workflows use `actions/checkout@v4`, `actions/upload-artifact@v4`,
`jurplel/install-qt-action@v4` (Qt 6.8.3, aqtinstall-backed, with Qt caching)
and require **no repository secrets** for the default jobs.

| Workflow | Trigger | Jobs | Artifacts |
| --- | --- | --- | --- |
| `ci.yml` | push to `main`, pull requests, manual | Desktop matrix: Ubuntu 24.04 x86_64, Ubuntu 24.04 arm64, Windows x86_64, macOS arm64. Installs Qt 6.8.3 + `qtserialport`, configures/builds/tests, packages, validates translations/icons on the primary Linux job | Linux/Windows/macOS packages (TGZ, ZIP, DMG where available) |
| `mobile.yml` | push/PR on source or packaging paths, manual | Android arm64-v8a release APK (unsigned), iOS unsigned device archive, WebAssembly wasm32 single-threaded bundle | APK, xcarchive ZIP, web bundle |
| `harmonyos.yml` | manual only | HarmonyOS NEXT HAP on a **self-hosted** Linux runner labeled `harmonyos`; optional signing from `HARMONYOS_SIGNING_*` secrets | HAP or generated DevEco project |
| `freebsd.yml` | weekly, push to `main`, manual | Best-effort FreeBSD 14 VM build/test/install/TGZ (`continue-on-error: true`) | FreeBSD TGZ |

Notes:

- CI uses **Qt 6.8.3** as the minimum supported LTS. To validate Qt 6.12, change
  `QT_VERSION` (and for Android match JDK 21/NDK r30; for Web match Emscripten
  5.0.5). Alternatively add a matrix entry.
- Linux CI packages only the TGZ: its Qt comes from aqtinstall, so DEB/RPM
  dependency metadata would be meaningless. Build DEB/RPM on the target
  distribution.
- Android CI installs no QtSerialPort module, matching the verified local
  build; the debug build can be produced with `--debug`. Signing secrets
  (`QT_ANDROID_KEYSTORE_*`) are not wired into CI by default.
- iOS CI produces an unsigned archive; signed IPAs require Apple credentials
  and a release signing environment.
- The HarmonyOS workflow cannot run on GitHub-hosted runners; see
  `packaging/harmony/README.md` for runner prerequisites.
- The FreeBSD job is intentionally best-effort and may fail when Qt packages
  are unavailable or renamed; a red run is a packaging-availability signal.
- Workflows have **not been executed** in the environment where they were
  added. Their YAML was validated locally.

## Verification record

This table distinguishes what was actually run from what is configured/expected.
It reflects the development host used while packaging was added: macOS arm64,
Qt 6.12.1 (desktop, Homebrew), CMake 4.5.1, Ninja, Xcode 27.2, plus a locally
installed Qt 6.12.1 Android arm64-v8a kit with NDK 30.0.15729638, JDK 21 and
Gradle 9.5.1.

| Area | Status | Evidence / notes |
| --- | --- | --- |
| Desktop build (macOS arm64, Qt 6.12.1) | **Verified** | Clean configure + `swprogrammer` build in `build/packaging`; no warnings from packaging hooks; linker warnings avoided by deployment-target auto-detection |
| Desktop install rules | **Verified (macOS layout)** | `cmake --install --prefix <tmp>` produced `swprogrammer.app` with `Info.plist`, `appicon.icns`, docs, LICENSE, examples; `LSMinimumSystemVersion`, bundle ID, category and icon keys correct |
| CPack TGZ / ZIP | **Verified (macOS)** | `cpack -G TGZ` / `-G ZIP` produced `SWProgrammer-0.1.0-macOS-arm64.{tar.gz,zip}`; contents have no build-host paths |
| CPack DragNDrop / DMG | **Not verified** | `hdiutil create` was denied in the sandboxed verification session (no disk-image creation allowed). The DMG path is implemented in `package-macos.sh` and targeted by CI; verify on a normal macOS session |
| macdeployqt deployment + codesign + ZIP | **Verified (macOS)** | `scripts/package-macos.sh --no-dmg` deployed Qt frameworks/QML, staged docs, signed and verified the bundle (`codesign --verify --deep --strict`), found no build-host paths in the main executable, produced a 58 MB ZIP + SHA256SUMS. The staged bundle launched and stayed running for 6 s with the Cocoa platform plugin. `macdeployqt` logged 66 rpath errors for unused optional addons from the Homebrew Qt (see caveat below) |
| Desktop build script + test suite (macOS, Qt 6.12.1) | **Verified** | `scripts/build-desktop.sh --build-type Release --tests` passed; 14/14 tests passed; bundle built |
| Android release APK (Qt 6.12.1, arm64-v8a, unsigned) | **Verified** | Both the direct CMake command and `scripts/build-android.sh --release` succeeded; 69.8 MB (66.6 MiB) release APK with 31 embedded translation catalogs (68.7 MB before translations), package `io.swprogrammer.app`, no platform permissions, arm64-v8a, minSdk 28 / targetSdk 37 / compileSdk 36. An installable test copy was signed with a throwaway local key (APK Signature Scheme v3 verified; SHA-256 `50340b970cd1d5796c56443575bcb2ee2075362bbf5dc4d9d4e1cad19c404da9`); unsigned release SHA-256 `a7929091964caf6f3dd1563407e61a3f04731a4c69ea2a9f7d45772d1cd95e1f`. See [Android](#android) |
| Android debug APK / signed APK / AAB / multi-ABI | **Not verified** | Script and Qt properties support them; signing requires a keystore |
| iOS/iPadOS build, archive, IPA | **Not verified** | No Qt for iOS kit installed; plists/storyboard validated with `plutil`/`ibtool`; CI targets unsigned archive |
| HarmonyOS HAP | **Not verified** | No OpenHarmony SDK, hvigor or Qt HarmonyOS kit; flow derived from Qt 6.12 source/docs |
| WebAssembly build | **Not verified** | No Qt wasm kit/Emscripten; shell/manifest/serve.py reviewed and `serve.py` smoke-tested with a placeholder bundle |
| Linux/Windows/FreeBSD builds and packages | **Not verified** | No matching host/Qt kit here; CMake branches, scripts and workflows are configured and CI-targeted |
| CI workflows | **Not executed** | YAML validated locally; no workflow runs claimed |

The final local verification run collected its artifacts in `dist/final/`
(ignored by Git): the unsigned and locally test-signed Android APKs,
`SWProgrammer-0.1.0-macOS-arm64.zip` (about 58 MB), and `SHA256SUMS`. The
packaging scripts themselves default to `dist/android/` and `dist/macos/`.
| Translation/icon/example generators | **Verified by their owners** | `scripts/check-translations.py`, `generate-icons.py --check`, `generate-examples.py --check` run in CI |
| Platform branch static checks | **Verified (configure only)** | Each `SWPPlatform.cmake` branch (Android, HarmonyOS, iOS, WebAssembly, Windows, Linux) configured with a fake target and emitted the expected target properties; `SWPInstall.cmake`'s Linux branch generated desktop/AppStream/icon install rules and `TGZ;DEB` CPack settings |
| Translation embedding for cross builds | **Verified** | `cmake/SWPTranslations.cmake` resolves host `lrelease` from Qt6::LinguistTools, `QT_HOST_PATH/bin`, or `PATH`. The Android release rebuild printed `Embedding 31 translation catalog(s) into 'swprogrammer' using <host Qt>/bin/lrelease` even though the Android kit lacks LinguistTools; the project lead also confirmed the desktop German capture loads embedded catalogs. `build-android.sh`, `build-ios.sh`, `build-web.sh` and `build-harmony.sh` accept `--host-qt` / `QT_HOST_PATH` so cross kits without LinguistTools still embed translations |

**macOS caveat from the verified run.** The local Homebrew Qt 6.12.1 has
inconsistent deployment targets (QtCore 14.4, qtdeclarative/qtserialport 27.0)
and installs optional QML addons into a shared directory; `macdeployqt`
therefore logged rpath errors for unused addons and produced a larger bundle
(Qt3D/Pdf/VirtualKeyboard/Timeline frameworks are absent from the deployment).
Deployment target auto-detection and the bundle signature/paths were verified;
the app launches from the deployed bundle. Official Qt builds do not exhibit
these package-manager artifacts.

## Troubleshooting

| Symptom | Cause / fix |
| --- | --- |
| `Could not find a package configuration file provided by "Qt6"` | Set `-DCMAKE_PREFIX_PATH=<Qt prefix>` or pass `--qt-prefix`; Qt must be 6.8+ |
| `Qt SerialPort not found: serial bootloader transports disabled` | Install the Qt SerialPort module for the target kit (or accept simulator/UF2/OpenOCD-only builds) |
| CMake error about `qt_add_qml_module`/Qt CMake API | Qt is older than 6.8 or CMake is older than 3.22 (3.25 for Qt 6.12) |
| `QML module not found` at runtime after deployment | `macdeployqt` needs `-qmldir=src/qml` (script does this); on Linux install the QML runtime packages for the modules imported by `src/qml` |
| macOS: `building for macOS-X, but linking with dylib ... built for newer version` | The Qt installation's modules target a newer macOS than Qt's minimum; use `--deployment-target` / `-DCMAKE_OSX_DEPLOYMENT_TARGET` at least the reported version, or use official Qt |
| macOS: app won't launch on Apple Silicon after manual build | The bundle was not signed; `package-macos.sh` ad-hoc signs the staged bundle |
| `hdiutil create failed` / permission denied | Sandboxed session or restricted environment; rerun on a normal desktop session or use `--no-dmg` |
| Android: `Expected '>', but got ' '` in AndroidManifest.xml | A `--` sequence is inside an XML comment in `packaging/android/AndroidManifest.xml` or overlay files; remove it |
| Android: unexpected INTERNET/storage permissions | The manifest contains `<!-- %%INSERT_PERMISSIONS -->`; SWProgrammer intentionally removes it |
| Android: Gradle cannot write cache | Set `GRADLE_USER_HOME` to a writable directory |
| Android: MOC/include path errors with relative paths | Build in a real directory, not under a symlinked `/tmp` path |
| Android: `Invalid minSdkVersion` | Qt 6.8+ requires minSdk ≥ 28; do not lower `SWP_ANDROID_MIN_SDK_VERSION` below 28 |
| iOS: archive fails with missing symbols/paths | Build a Release configuration before archiving (`build-ios.sh` does this); ensure the Xcode selected matches Qt's supported Xcode/SDK |
| iOS: simulator won't run on Apple Silicon | Qt simulator libraries are x86_64; enable Rosetta and the universal iOS platform component |
| iOS: `-exportArchive` signing errors | Check `--team-id`, Xcode account/provisioning (`--allow-provisioning-updates`), or supply `--export-options` with manual provisioning profiles |
| HarmonyOS: `harmonydeployqt` cannot find template/hvigor | Pass `--host-qt`, `--hvigor`/`QT_HARMONYOS_HVIGOR`; ensure `OHOS_SDK_ROOT`; check the kit is Qt 6.12 for HarmonyOS |
| HarmonyOS: signing validation error | Provide all four signing fields plus one complete password pair; see `packaging/harmony/harmony.env.example` |
| Web: `SharedArrayBuffer is not defined` or threaded build hangs | Serve with COOP/COEP (`serve.py --threads`) over HTTPS or `http://localhost`, and use a multi-threaded Qt wasm kit |
| Web: wasm fails to stream-compile | Server must send `Content-Type: application/wasm`; check `serve.py` or CDN configuration |
| CPack: DEB/RPM generator skipped | Install `dpkg-deb`/`rpmbuild`; check the configure log for `SWProgrammer CPack generators` |
| CPack DEB: `dpkg-shlibdeps` errors | Qt was not installed from distribution packages; provide `--deb-depends` and build in a distro-native environment, or use the TGZ/AppImage |
| Linux: serial port permission denied | Add the user to `dialout` (or `uucp`) and re-login; check with `ls -l /dev/ttyACM0`; consider a udev rule |
| FreeBSD CI fails installing Qt packages | FreeBSD package availability/renaming or VM timeout; the job is best-effort — adjust package names or Qt version |

## Reproducibility and security

- Artifact names embed the project version, platform and architecture, and
  every packaging script writes a `SHA256SUMS` file next to its artifacts.
- No signing material, team IDs, credentials or host-specific paths are
  committed. `scripts/build-ios.sh`, `build-android.sh` and `build-harmony.sh`
  read secrets only from environment variables; `harmonyos.yml` materializes
  signing files under `$RUNNER_TEMP` and deletes them in an `always()` step.
- `.gitignore` already excludes build trees, `dist/`, audio/video artifacts,
  APK/IPA/HAP/DMG/DEB/RPM and key/certificate files; `git status` should stay
  clean after a local packaging run (artifacts appear under `dist/`, which is
  ignored).
- Installed files and packages contain only relative paths; verification checks
  for build-host Qt paths on macOS and scans generated manifests for
  permissions.
