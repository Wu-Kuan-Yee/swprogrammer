# Platform support

SWProgrammer is a Qt 6 / QML / C++20 application. This document describes which
platforms and architectures are supported, what is actually built and tested
versus configured or expected, which flash backends work where, and the
hardware/permission constraints users and packagers will encounter.

For build and packaging commands, see [packaging.md](packaging.md). For backend
protocol behaviour and limitations, see [backends.md](backends.md). For the
architecture layering that makes the core portable, see
[architecture.md](architecture.md).

## Status legend

| Label | Meaning |
| --- | --- |
| **Verified** | Built and/or packaged on the development host with the stated configuration; packaging or launch was exercised. |
| **CI-targeted** | Packaging configuration and a GitHub Actions job exist; the job has **not** been executed in this workspace. |
| **Configured** | CMake/scripts/templates exist and were statically checked, but no build was run. |
| **Community / expected** | Should work by building Qt 6.8+ for the platform (or using a distribution Qt), but is not CI-tested or maintained by the project. |
| **Unsupported** | Known not to work or out of scope. |

No physical hardware flashing (real STM32, AVR, UF2 device or OpenOCD probe) was
exercised in the verification work behind this document; backend behaviour is
covered by simulated transports and automated tests. See
[Verification summary](#verification-summary).

## Support matrix

### Desktop

| Platform | Architectures | Status | Notes |
| --- | --- | --- | --- |
| Linux | x86_64 | **CI-targeted** | Ubuntu 24.04 x86_64 job with Qt 6.8.3 + SerialPort; not yet run. Desktop Qt 6.8+ from distribution or Qt installer. |
| Linux | arm64 (aarch64) | **CI-targeted** | Ubuntu 24.04 arm64 job with Qt 6.8.3 (`linux_gcc_arm64`); not yet run. Qt 6.8+ offers official Linux arm64 binaries. |
| Linux | armv7 (32-bit ARM), 32-bit x86 | Community / expected | Distro/community Qt 6 builds or source build. Core uses 64-bit address arithmetic; 32-bit address space limits very large firmware images. Not CI-tested. |
| Linux | riscv64 | Community / expected | Debian/Ubuntu riscv64 and vendor Qt 6 builds, or build Qt from source. Little-endian; not CI-tested. |
| Linux | loongarch64 | Community / expected | Requires a LoongArch Qt 6 build from the distribution/vendor or source. Not CI-tested. |
| Linux | ppc64le | Community / expected | Little-endian; distribution Qt 6 or source build. Not CI-tested. |
| Linux | s390x (big-endian) | Community / expected | Big-endian; distribution Qt 6 or source build if available. Parsers are endian-safe by construction (see [Architecture portability](#architecture-portability)), but no big-endian hardware/emulator run was performed. |
| Linux | other (mips, sparc, …) | Unsupported | Not supported by Qt 6 or not tested; source build not recommended. |
| macOS | arm64 (Apple Silicon) | **Verified** | Qt 6.12.1, macOS 14.4+ (auto-detected deployment target), CMake 4.5.1, Ninja, Xcode command line tools. Build, install rules, `macdeployqt` deployment, ad-hoc codesign, ZIP, CPack TGZ verified; staged bundle launched successfully. DMG creation not verified (sandboxed `hdiutil`). |
| macOS | x86_64 | Community / expected | Qt 6.8+ ships universal macOS binaries; not run on Intel hardware here. Universal builds via `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` when Qt is universal. |
| Windows | x86_64 | **CI-targeted** (configured, not run) | Qt 6.8.3 MSVC 2022 job; `package-windows.ps1`, resource/manifest, `windeployqt`, ZIP and optional NSIS installer are configured but not executed here. |
| Windows | ARM64 | Community / expected | Qt 6.12 supports Windows on ARM64 with MSVC; scripts are architecture-neutral (`-DCMAKE_PREFIX_PATH` to an arm64 Qt). Not tested. |
| Windows | ARM64EC | Community / expected | Qt 6.12 supports ARM64EC (no installer packages); not tested. |
| FreeBSD | x86_64 (14.x) | **CI-targeted**, best-effort | `freebsd.yml` builds/tests/installs in a FreeBSD 14 VM (`continue-on-error`); not yet run. Qt 6 from `qt6-*` packages. |
| NetBSD, OpenBSD, DragonFly BSD | x86_64, arm64 (where Qt exists) | Community / expected | Build against the BSD's Qt 6 packages (pkgsrc/ports) or source. Not tested. |
| Solaris 11 / illumos | x86_64, sparc (if Qt) | Community / unsupported | Qt 6 has no official Solaris/illumos support. Possible source build with GCC/Clang; serial devices under `/dev/term/*` with `uucp`/`dialout` access. Not tested. |

### Mobile and Web

| Platform | Architectures | Status | Notes |
| --- | --- | --- | --- |
| Android | arm64-v8a | **Verified** (release, unsigned) | Qt 6.12.1 Android kit, NDK 30.0.15729638, JDK 21, Gradle 9.5.1; 69.8 MB (66.6 MiB) APK with 31 embedded translation catalogs, package `io.swprogrammer.app`, minSdk 28, targetSdk 37, compileSdk 36; no platform permissions (only AndroidX's app-scoped signature permission). An installable test copy was signed with a throwaway local key and v3-verified. No QtSerialPort in that kit. CI targets Qt 6.8.3 (JDK 17, NDK 26.1.10909125). |
| Android | armeabi-v7a, x86_64, x86 | Configured / expected | Qt supports these ABIs; `build-android.sh` supports `--abis`/`--all-abis`. Not built here. |
| iOS / iPadOS | arm64 (iPhone, iPad) | **Configured / CI-targeted** | `Info.plist`, launch screen, asset catalog and `build-ios.sh` (unsigned archive, IPA, simulator) configured; plists/storyboard validated with `plutil`/`ibtool`. Not archived here (no Qt iOS kit); CI targets an unsigned archive. |
| HarmonyOS NEXT | arm64-v8a (devices), x86_64 (emulator) | **Configured / self-hosted CI** | Qt 6.12 technology preview on Linux hosts. Target properties and `build-harmony.sh` configured from Qt 6.12 sources; not built here. `harmonyos.yml` requires a self-hosted `harmonyos` runner. |
| WebAssembly | wasm32 | **Configured / CI-targeted** | Qt 6.8.3 + Emscripten 3.1.56 single-threaded CI job; custom shell, PWA manifest and `serve.py` prepared. Not built here (no wasm kit/Emscripten). |
| WebAssembly (multi-threaded) | wasm32 | Configured / expected | Requires a `wasm_multithread` Qt kit plus COOP/COEP headers (`serve.py --threads`). Not built here. |
| Web on mobile browsers | wasm32 | Community / expected | Qt runs on mobile browsers but does not guarantee all features; test before relying on it. |

### Embedded and other

| Platform | Status | Notes |
| --- | --- | --- |
| Embedded Linux (Yocto, Buildroot, Boot to Qt, generic cross-SDK) | Community / expected | Cross-compile with the SDK's Qt 6.8+; see [packaging.md](packaging.md#embedded-linux-yocto-buildroot-boot-to-qt). Serial/UF2/OpenOCD depend on sysroot and image contents. Not cross-compiled here. |
| QNX, INTEGRITY, VxWorks | Unsupported / out of scope | Qt supports some of these in LTS releases, but SWProgrammer has no packaging or platform support for them. |
| Bare-metal / RTOS without Qt | Unsupported | SWProgrammer is a host-side flashing utility, not an on-target runtime. |

## Verification summary

What was actually run while this documentation and packaging were added
(development host: macOS arm64; Homebrew Qt 6.12.1 desktop; CMake 4.5.1; Ninja;
Xcode 27.2; plus a locally installed Qt 6.12.1 `android_arm64_v8a` kit, NDK
30.0.15729638, Temurin JDK 21, Gradle 9.5.1):

| Item | Result |
| --- | --- |
| Desktop configure + build (macOS arm64, Qt 6.12.1) | Passed; packaging hooks no longer introduce linker warnings (deployment target auto-detected as 27.0 because Homebrew's qtdeclarative/qtserialport are built for the host macOS; official Qt 6.12 yields 14.4) |
| Desktop test suite (`scripts/build-desktop.sh --tests`) | Passed; 13/13 Qt Test binaries passed in Release |
| Desktop install (`cmake --install --prefix <tmp>`) | Passed; `swprogrammer.app` contains `Info.plist` (bundle ID `io.swprogrammer.app`, category, icon, `LSMinimumSystemVersion`), `appicon.icns`, docs, LICENSE and example firmware |
| CPack `TGZ` and `ZIP`, `DragNDrop` | `TGZ` and `ZIP` produced correctly and contain no build-host paths. `DragNDrop` failed because `hdiutil` is not permitted to create disk images in the sandboxed session; the DMG path is implemented and CI-targeted but unverified |
| `scripts/package-macos.sh --no-dmg` | Passed end-to-end: build → `macdeployqt` → stage/docs → ad-hoc codesign → `codesign --verify --deep --strict` → no build-host library paths in the main executable → ZIP + SHA256SUMS. The staged bundle launched and stayed running for 6 s with the Cocoa platform plugin |
| Final local artifacts | Collected under `dist/final/` (ignored by Git): unsigned and test-signed Android arm64 APKs, `SWProgrammer-0.1.0-macOS-arm64.zip` (~50 MB), and `SHA256SUMS`; verified with `shasum -a 256 -c` |
| Android release APK | Passed: Qt 6.12.1 `android_arm64_v8a`, NDK 30.0.15729638, JDK 21, Gradle 9.5.1, compileSdk `android-36` (targetSdk 37); 69.8 MB (66.6 MiB) release APK via `scripts/build-android.sh --release` with 31 embedded translation catalogs (host `lrelease`), package `io.swprogrammer.app`, arm64-v8a; no platform permissions (merged manifest has only AndroidX's app-scoped signature permission), unsigned (Gradle `assembleRelease` without keystore); an installable test copy was signed with a throwaway local key and verified with APK Signature Scheme v3 (SHA-256 `f5bdc81256265e93538692cde850b44c4b7e069a825cc2632cb12b9b8e0dfeb7`, unsigned release SHA-256 `800ceab39444748dd1880206aa9c64681e35cad590604e09e14ccecf4150ad0f`). Build must use a real (non-symlink) build path and a writable `GRADLE_USER_HOME` with the Gradle distribution cached or downloadable |
| iOS/iPadOS archive, IPA, simulator build | Not run (no Qt for iOS kit). `Info.plist` and `ExportOptions.plist` pass `plutil -lint`; `LaunchScreen.storyboard` compiles with `xcrun ibtool` |
| HarmonyOS HAP | Not run (no OpenHarmony SDK, hvigor or Qt for HarmonyOS kit) |
| WebAssembly bundle | Not run (no Qt wasm kit/Emscripten). `serve.py` tested with a placeholder bundle; MIME types, COOP/COEP headers and error handling exercised |
| Linux, Windows, FreeBSD builds/packages | Not run (no matching host/Qt kit); scripts and workflows are configured and statically checked |
| CI workflows | Not executed; YAML validated locally |
| CMake platform branches and Linux install rules | Configure-only checks with fake targets verified that each branch sets the expected target properties, and that the Linux install rules/CPack settings are generated correctly |
| Translation/icon/example generators | Owned by the respective subsystem work: `scripts/check-translations.py`, `generate-icons.py --check`, `generate-examples.py --check`; CI runs them on the primary Linux job |
| Translation embedding across kits | Verified: host `lrelease` (Qt6::LinguistTools, `QT_HOST_PATH/bin`, or `PATH`) embedded 31 catalogs in the Android release build (the Android kit has no LinguistTools; host Qt 6.12.1 `lrelease` was used); the project lead confirmed the desktop German capture loads embedded catalogs |

Known verified-host caveat: the Homebrew Qt used for the macOS verification has
mixed deployment targets and a shared QML directory containing optional addons
(Qt3D, Pdf, VirtualKeyboard, Timeline, …). `macdeployqt` copies the whole
`QtQuick` QML module and logs rpath errors for those unused addons; the deployed
bundle is larger than one built against official Qt. The app runs; official Qt
builds do not have these package-manager artifacts. Details in
[packaging.md](packaging.md#macos).

## Architecture portability

**Qt 6.8+ is the baseline.** The code uses standard C++20, Qt Core/Gui/Qml/Quick
APIs available on every Qt 6.8 target, and optional capabilities detected at
configure time. No platform-specific code is required for the core.

- **Endianness:** multi-byte fields in firmware formats are decoded with
  `qFromLittleEndian` / `qFromBigEndian`; checksums are byte-oriented; ELF
  parsing supports 32/64-bit and little- and big-endian images. The code is
  designed to be endian-safe, so big-endian targets (s390x, ppc64) are
  theoretically supported by building Qt 6 and the app there. **No big-endian
  run has been verified**; validate with the firmware test suite on such a
  target before relying on it.
- **Address width:** file offsets and memory addresses use 64-bit arithmetic
  with overflow checks. 32-bit targets work, but the process address space
  bounds how large an image can be loaded/parsed; the default input limit is
  256 MiB (`docs/backends.md`).
- **Data model:** no assumptions about `long`/pointer sizes, unaligned access or
  struct packing in parsers; serial/UF2/OpenOCD paths use Qt APIs or
  `QProcess`.
- **Qt module availability:** `Qt6::SerialPort` is optional. When the module is
  absent (some mobile/Web/embedded kits), the serial backends are compiled out
  and the app still builds with simulator, UF2, OpenOCD (where a process can be
  spawned) and firmware inspection. `Qt6::LinguistTools` is optional; host
  `lrelease` is resolved through `QT_HOST_PATH`/`PATH` as well, and without any
  `lrelease` the app uses English source strings.
- **32-bit Android/Linux:** Qt 6.8 supports `armeabi-v7a` Android; desktop
  32-bit Linux builds are community/distribution builds. The 256 MiB input cap
  and 64-bit arithmetic avoid overflow issues, but huge images may exhaust
  32-bit address space.
- **Big-endian QML/rendering:** Qt Quick on big-endian Linux is a community Qt
  configuration; rendering support depends on the Qt build and GPU drivers.
  Treat big-endian GUI operation as community/experimental.

### Qt 6.8 versus Qt 6.12 target matrix

| Topic | Qt 6.8 LTS | Qt 6.12 |
| --- | --- | --- |
| Linux official binaries | x86_64, arm64 (Ubuntu 24.04 / Debian 12 base) | x86_64, arm64 |
| macOS | 12+ (Xcode 15, macOS 14 SDK) | 14.4+ (Xcode 16, macOS 15 SDK) |
| Windows | 10 (1809+)/11, x86_64, ARM64 | 10 (last release supporting Win10)/11, x86_64, ARM64, ARM64EC |
| Android | API 28–35, NDK 26.1.10909125 or 27.2.12479018, JDK 17, Gradle 8.x/AGP 8.7 | API 28–37, NDK r30, JDK 21, Gradle 9.5.1/AGP 9.2.1 |
| iOS | iOS 16+ (Xcode 15+) | iOS 18+ (Xcode 16+) |
| WebAssembly | Emscripten 3.1.56 | Emscripten 5.0.5 |
| HarmonyOS NEXT | Not supported | Technology preview (Linux host; arm64-v8a devices, x86_64 emulator) |

## Backend and capability matrix

`✓` = available; `—` = unavailable; `△` = available only with extra setup or
platform caveats.

| Platform | Simulator | Firmware inspection | Serial UART (STM32/AVR) | UF2 volume | OpenOCD | Firmware import | History/settings |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Linux (desktop) | ✓ | ✓ | △ QtSerialPort + device access | △ OS-mounted volume | △ OpenOCD installed + udev rules | File dialog / CLI arg | Persistent (`~/.config`, `~/.local/share`) |
| macOS | ✓ | ✓ | △ QtSerialPort + device access (verified build compiled SerialPort; no hardware test) | △ `/Volumes/...` | △ OpenOCD (Homebrew/installed) | File dialog / CLI arg | Persistent (`~/Library/Preferences`, `Application Support`) |
| Windows | ✓ | ✓ | △ QtSerialPort + COM port/driver | △ drive letter | △ `openocd.exe` + probe driver | File dialog / CLI arg | Persistent (registry/INI + `%APPDATA%`) |
| FreeBSD / BSD | ✓ | ✓ | △ QtSerialPort + `/dev/cuaU*` | △ manual/automount | △ `openocd` package | File dialog / CLI arg | Persistent (user config dirs) |
| Solaris / illumos | ✓ | ✓ | △ only if built with QtSerialPort; `/dev/term/*` | △ manual mount | △ build from source | File dialog / CLI arg | Persistent |
| Android | ✓ | ✓ | — (no QtSerialPort in verified build; USB-OTG requires USB Host API, not implemented) | — (cannot mount USB mass storage) | — (cannot spawn processes) | System document picker | Persistent (app-private) |
| iOS / iPadOS | ✓ | ✓ | — | — | — | Files picker / document picker | Persistent (app sandbox) |
| HarmonyOS NEXT | ✓ (expected) | ✓ (expected) | — (expected; no device-node/USB access in app sandbox) | — | — | System file picker | Persistent (app sandbox) |
| WebAssembly | ✓ | ✓ | — (no WebSerial; QtSerialPort not in wasm port) | — | — | Browser file picker | Not guaranteed across reloads |
| Embedded Linux | ✓ | ✓ | △ QtSerialPort in sysroot + device node/udev | △ mounted volume/FAT | △ OpenOCD in image | File dialog / CLI arg | Persistent on writable storage |

Notes:

- "Firmware inspection" (BIN, Intel HEX, Motorola S-record, UF2, ELF parsing,
  checksums, segment validation) is pure host-side code and works on every
  platform that runs Qt Core.
- The simulator runs the full preparation/erase/write/verify/reset workflow
  without hardware and is available everywhere, including mobile, Web and
  HarmonyOS.
- OpenOCD is an external executable discovered on `PATH` or configured in
  Settings; mobile and Web applications cannot spawn it and do not bundle it.
- The backend-specific limitations (e.g. UF2 write-only, OpenOCD config strings,
  STM32 256-byte writes, STK500v1 only) are documented in
  [backends.md](backends.md).

### Serial device names and permissions

| Platform | Typical device names | Access |
| --- | --- | --- |
| Linux | `/dev/ttyACM0` (CDC-ACM: STM32, Arduino), `/dev/ttyUSB0` (CH340/CP210x/FTDI) | Add user to `dialout` (Debian/Ubuntu/Fedora/openSUSE) or `uucp` (Arch); re-login. Verify with `ls -l`. udev rule can grant a specific adapter. Watch for ModemManager/brltty probing. |
| macOS | `/dev/cu.usbmodem*`, `/dev/cu.usbserial*` | No group membership needed. Most USB-UART bridges work with built-in drivers; some clones need a vendor driver. Use `cu.*` rather than `tty.*`. |
| Windows | `COM1`…`COMx` | No admin needed once the driver is installed. Windows 10/11 often installs CH340/CP210x/FTDI via Windows Update; otherwise install the vendor driver. |
| FreeBSD | `/dev/cuaU0` (outgoing), `/dev/ttyU0` | Typically `dialout` group membership; verify with `ls -l /dev/cuaU*`. |
| NetBSD/OpenBSD | `/dev/ttyU*` / `/dev/cuaU*` | Grant access to the device node (group varies, commonly `dialout` or `wheel`/`operator`); verify with `ls -l`. |
| Solaris/illumos | `/dev/term/a`, `/dev/term/0` … | Typically `uucp` group (Solaris) or `dialout` (illumos); verify with `ls -l /dev/term/*`. |
| Embedded Linux | `/dev/ttyS*`, `/dev/ttyACM*`, `/dev/ttyUSB*` | udev rule or service user in `dialout`; ensure the UART driver is enabled in the kernel/device tree. |

For STM32 serial flashing the MCU must be in its ROM bootloader (usually BOOT0
high or BOOT button held) with USART pins wired to the USB-UART bridge. For AVR
STK500v1/optiboot, boards with a USB-serial bridge reset into the bootloader via
DTR/RTS; bare UART wiring needs a manual reset. See [backends.md](backends.md).

### UF2, OpenOCD and mobile constraints

- **UF2** requires the host OS to mount the bootloader's FAT volume. That works
  on desktop Linux (automounter/`udisks`), macOS (`/Volumes`), Windows (drive
  letter), FreeBSD (if mounted, e.g. `msdosfs`), and embedded Linux with a mount
  helper. Android, iOS/iPadOS, HarmonyOS and Web cannot mount arbitrary USB mass
  storage from an app, so UF2 targets are not listed there.
- **OpenOCD** requires an external OpenOCD installation (and probe drivers:
  udev rules on Linux, vendor/WinUSB drivers on Windows, usually driverless on
  macOS for ST-Link/CMSIS-DAP). Android, iOS/iPadOS, HarmonyOS and Web cannot
  spawn processes. For embedded Linux, install OpenOCD in the image.
- **Android USB host:** the current build does not implement Android's USB Host
  API, so USB-OTG serial adapters are not accessible. Qt SerialPort on Android
  only opens `/dev` nodes and is not part of the verified Android kit. The
  manifest declares `android.hardware.usb.host` as optional for future work and
  requests no permissions.
- **iOS/iPadOS and HarmonyOS:** apps are sandboxed; there is no serial device
  access, no mounted-volume access and no process spawning. Firmware import uses
  the system file picker (Files app / document picker); history and settings
  stay in the app sandbox.
- **Web:** the browser sandbox provides no serial, USB mass-storage or process
  access. Only the simulator and firmware inspection are available; files are
  chosen via the browser file picker.

## Platform notes

### Linux

- Qt 6.8+ from the distribution (where available), the Qt Online Installer, or
  aqtinstall. Qt 6.12 binary packages are built on Ubuntu 24.04 (glibc 2.39
  baseline); older distributions need a distribution Qt 6.8+ or a source build.
- Desktop integration: `.desktop` entry, AppStream metainfo and hicolor icons are
  installed by `cmake/SWPInstall.cmake`; the desktop/app icon ID is
  `io.swprogrammer.SWProgrammer`.
- UART flashing needs `Qt6::SerialPort` and device permissions; see the serial
  table above.
- Supported display servers: X11 and Wayland via Qt's platform plugins. The
  desktop entry sets `StartupWMClass=swprogrammer`; `main.cpp` sets the desktop
  file name to `io.swprogrammer.SWProgrammer` for Wayland `app_id`/X11
  `_KDE_NET_WM_DESKTOP_FILE`.

### macOS

- Qt 6.8 requires macOS 12+; Qt 6.12 requires macOS 14.4+. The development
  verification used Qt 6.12.1 on macOS arm64 with the deployment target
  auto-detected as described in [packaging.md](packaging.md#macos).
- Serial: `/dev/cu.usbmodem*`/`/dev/cu.usbserial*`; no group setup. The verified
  build compiled with QtSerialPort, but no physical serial flashing was tested.
- UF2 volumes appear under `/Volumes`; OpenOCD is available from Homebrew or
  another installation.
- App Sandbox is off by default so serial devices and file pickers work without
  extra entitlements. A sandboxed Mac App Store build would need
  `com.apple.security.device.serial` and file-access entitlements and should be
  tested end-to-end.
- Apple Silicon requires at least ad-hoc signing to launch; `package-macos.sh`
  signs the staged bundle.

### Windows

- Qt 6.8/6.12 support Windows 10 (1809+) and Windows 11 with MSVC 2022/2026 or
  MinGW-w64; Windows on ARM64 is supported by Qt 6.12. Qt 6.12 is the last Qt
  release supporting Windows 10.
- The executable is a GUI-subsystem app (no console window) with an embedded
  icon, `VERSIONINFO` and an application manifest (PerMonitorV2 DPI awareness,
  long paths, `asInvoker`).
- Serial uses `COMx`; no admin rights are needed. UF2 appears as a drive letter;
  OpenOCD is `openocd.exe` on `PATH` or configured in Settings.
- `windeployqt --compiler-runtime` bundles the MSVC runtime; code signing with
  `signtool` is the release operator's responsibility (see
  `packaging/windows/README.md`).

### BSD

- FreeBSD: install `qt6-base`, `qt6-declarative`, `qt6-svg`, `qt6-tools`,
  `qt6-translations` and optionally `qt6-serialport` (+ `qt6-quickcontrols2` on
  layouts where it is separate), plus `cmake`, `ninja`, `pkgconf`. Configure
  with `-DCMAKE_PREFIX_PATH=/usr/local`. The install rules and CPack TGZ work as
  on Linux. `.github/workflows/freebsd.yml` is a best-effort VM check.
- Serial: `/dev/cuaU*`/`/dev/ttyU*`, usually `dialout` group. UF2 volumes must be
  mounted (`msdosfs`); OpenOCD is available as a package.
- NetBSD/OpenBSD/DragonFly: build against the platform's Qt 6 packages or a
  source build; serial naming and permissions follow the platform's device
  conventions. Not tested.
- The code and core tests are POSIX-neutral (C++20 + Qt); there is no
  BSD-specific code path beyond device discovery through Qt SerialPort.

### Solaris and illumos

- Qt 6 does not officially support Solaris/illumos; a source build (GCC/Clang)
  is required, and GUI/OpenGL support depends on the platform's Qt port.
- Serial devices are under `/dev/term/*`; access typically requires the `uucp`
  group (Solaris) or `dialout` (illumos). Verify ownership with `ls -l`.
- UF2 requires mounting the FAT volume; OpenOCD would have to be built from
  source. Install rules and CPack TGZ are platform-neutral and can be used once
  Qt builds.
- Treat Solaris/illumos as community/experimental; no CI or verification exists.

### iOS and iPadOS

- Requires macOS + Xcode and a Qt for iOS kit. Qt 6.8 supports iOS 16+ with
  Xcode 15+; Qt 6.12 supports iOS 18+ with Xcode 16+.
- Universal iPhone/iPad app (`TARGETED_DEVICE_FAMILY=1,2`), responsive layout,
  launch storyboard, asset-catalog icon set.
- No serial, UF2 or OpenOCD; simulator and firmware inspection only. Firmware is
  imported via the Files/document picker; `UIFileSharingEnabled` and
  `LSSupportsOpeningDocumentsInPlace` are enabled for file sharing.
- Signed IPAs require an Apple Developer team and provisioning; CI only builds
  an unsigned device archive. See [packaging.md](packaging.md#ios-and-ipados).

### HarmonyOS NEXT

- Qt 6.12 technology preview; host development on Linux. Devices are
  `arm64-v8a`; emulator is `x86_64`.
- Apps are sandboxed like other mobile platforms: simulator and firmware
  inspection are expected to work; serial, UF2 and OpenOCD are unavailable.
- No OpenHarmony SDK, hvigor or Qt HarmonyOS kit was available for verification;
  the packaging flow is configured from Qt 6.12's `Qt6HarmonyOSMacros.cmake`,
  `harmonydeployqt` and documentation. See
  [packaging/harmony/README.md](../packaging/harmony/README.md).

### WebAssembly

- Qt 6.8 pairs with Emscripten 3.1.56; Qt 6.12 with Emscripten 5.0.5. Binary Qt
  wasm packages are static; single-threaded and multi-threaded variants exist.
- Supported browsers follow Qt: current Chrome, Edge, Firefox and Safari;
  WebGL 2 is recommended. Mobile browser support is best-effort.
- Multi-threaded builds need cross-origin isolation (COOP `same-origin` + COEP
  `require-corp`) and a secure context; `packaging/web/serve.py --threads`
  provides the headers locally.
- No serial, UF2 or OpenOCD; browser file picker import; persistence of
  settings/history across reloads is not guaranteed.
- Not built or browser-tested in this workspace; see
  [packaging.md](packaging.md#webassembly).

### Embedded Linux

- Cross-compile with the SDK's Qt 6.8+; the same CMake project, install rules
  and optional desktop integration apply. Serial is available when QtSerialPort
  is in the sysroot and the user/udev grants device access; UF2 needs a mounted
  FAT volume; OpenOCD must be installed in the image.
- For kiosk/headless devices launch with `eglfs`, `linuxfb`, `wayland` or
  `vnc`; ensure fonts for the UI languages installed in the image (especially
  CJK) and a writable location for settings/history.
- Not cross-compiled or verified in this workspace.

## Internationalization

- English is the source language; the UI is designed for 32 languages
  (English plus 31 locales listed in `scripts/check-translations.py` and
  `LanguageManager`: `be`, `ca`, `cs`, `da`, `de`, `el`, `eo`, `es`, `fi`,
  `fr`, `hu`, `id`, `it`, `ja`, `ka`, `ko`, `nb`, `nl`, `pl`, `pt_BR`,
  `pt_PT`, `ro`, `ru`, `sr`, `sv`, `th`, `tr`, `uk`, `vi`, `zh_CN`, `zh_TW`).
  No right-to-left locale is currently targeted.
- Catalogs live in `i18n/*.ts`, are generated/maintained with
  `scripts/update-translations.py` and validated with
  `scripts/check-translations.py`. `cmake/SWPTranslations.cmake` resolves
  `lrelease` from Qt6::LinguistTools, the host Qt (`QT_HOST_PATH`), or `PATH`
  (important for cross builds: Android/iOS/Web/HarmonyOS kits do not always ship
  LinguistTools) and embeds the compiled catalogs under `qrc:/i18n`; without any
  `lrelease`, the app builds with English source strings.
- Qt's own base translations (`qtbase_*.qm`) are loaded at runtime when present
  next to the deployed Qt libraries (`windeployqt` and `macdeployqt` can deploy
  Qt translations; Android and embedded packages should include them
  explicitly if localized standard dialogs are wanted).
- Translation loading works identically on desktop, Android, iOS, HarmonyOS and
  Web because catalogs are embedded in the Qt resource system; language
  selection persists via QSettings. CJK and complex-script rendering depends on
  system fonts: Android/iOS/HarmonyOS/macOS/Windows provide them; Linux and
  embedded images may need `fonts-noto-cjk` or similar.
- Accessibility: the QML UI provides focus handling, labels and reduced-motion
  support; platform accessibility bridges (macOS VoiceOver, Windows UI
  Automation, Android TalkBack/iOS VoiceOver) depend on Qt's platform plugins
  and were not verified in this workspace.

## Out of scope

- On-target (MCU-side) code, bootloader/firmware creation, or DFU/USB-DFU
  protocols other than the documented backends.
- iOS/iPadOS/HarmonyOS/Android serial or USB-host flashing, WebSerial, or any
  arbitrary native process execution from mobile/Web apps.
- App Store / Google Play / AppGallery submission automation, notarization
  credential management, or signing key storage in the repository.
- Reproducible-build attestation or binary transparency infrastructure.
- 32-bit x86 macOS, Windows 7/8, or Qt 5.
