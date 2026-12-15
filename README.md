# SWProgrammer

**A fast, portable firmware flashing utility built with Qt 6, QML, and C++20.**

SWProgrammer inspects compiled firmware images and writes them to
microcontrollers, UF2 bootloader volumes, and OpenOCD-compatible debug targets
through a focused, adaptive interface. It runs on desktop operating systems and
is packaged for Android, iOS/iPadOS, HarmonyOS NEXT, and the Web from the same
codebase.

![SWProgrammer Flash page in light mode](docs/screenshots/flash-light.png)

## Highlights

- **Real flashing backends:** STM32 UART system bootloader (ST AN3155), AVR
  STK500v1/optiboot, UF2 USB mass-storage bootloaders, OpenOCD SWD/JTAG probes,
  plus a virtual target for safe end-to-end practice and testing.
- **Careful image handling:** parses raw `.bin`, Intel `.hex`, Motorola
  `.srec`, `.uf2`, and ELF (32/64-bit, little/big endian); validates checksums,
  layout, overlaps, and address overflow; reports SHA-256 and CRC-32.
- **Fast and responsive:** all parsing, hashing, discovery, and device I/O run
  off the GUI thread; progress is throttled; transfer chunks are bounded and
  cancellable; the interface stays smooth from small phones to wide desktops.
- **Adaptive layout:** bottom navigation on compact widths, an icon rail on
  medium widths, and a labelled sidebar on wide windows, with a two-column flash
  workspace where space permits.
- **Appearance controls:** Auto/Light/Dark themes, four accent palettes,
  comfortable/compact density, normal/large text, and reduced motion.
- **Input-friendly:** mouse, trackpad, touch, pen, keyboard shortcuts, drag and
  drop, visible focus rings, and 44 px touch targets.
- **32 languages:** English plus 31 translations (see [Languages](#languages)),
  live language switching, and localized dates, numbers, logs, and errors.
- **No telemetry, no network calls.** Firmware goes only to the target you
  choose.

## Screenshots

| Dark progress | Compact layout |
| --- | --- |
| ![Flashing in dark mode](docs/screenshots/flash-dark-progress.png) | ![Compact layout](docs/screenshots/flash-mobile.png) |

More views are available in [docs/screenshots](docs/screenshots/).

## Supported firmware formats

| Format | Extensions | Address source | Notes |
| --- | --- | --- | --- |
| Raw binary | `.bin` | Load address in the UI (default `0x08000000`) | Single segment |
| Intel HEX | `.hex`, `.ihex`, `.ihx` | Extended linear/segment records; entry from start records | Checksums and overlap validated |
| Motorola S-record | `.srec`, `.s19`, `.s28`, `.s37` | S1/S2/S3 records; entry from S7/S8/S9 | Checksums and record counts validated |
| UF2 | `.uf2` | Per-block target addresses | Block magic, lengths, counts, and overlaps validated |
| ELF | `.elf`, `.axf`, `.out` | `PT_LOAD` segments; entry from `e_entry` | 32/64-bit, little/big endian, executable images |

The loader rejects malformed, truncated, overlapping, or oversized inputs
(default limit 256 MiB) with an actionable inline error and never writes
partial data.

## Targets and backends

| Backend | Hardware / tools | Erase | Verify | Reset | Notes |
| --- | --- | --- | --- | --- | --- |
| Virtual target | None | Yes | Yes | Yes | Simulated 2 MiB flash at ~160 KB/s; used for demos and tests |
| STM32 UART bootloader | STM32 in system bootloader mode + USB-UART adapter | Mass erase | Yes | GO | AN3155; 8E1; 256-byte writes; UART only (not USB DFU) |
| AVR STK500 bootloader | Classic AVR with optiboot/STK500v1 (e.g. Arduino Uno, Nano, Mega; native-USB boards need a manual reset) | Chip erase | Yes | Leave prog mode | 8N1; signature/page-size detection; word-addressed flash; up to 256 KiB |
| UF2 bootloader | RP2040/RP2350, nRF52, SAMD, ESP32-S2/S3 and other UF2 devices | Bootloader-managed | Bootloader-managed | Automatic | Copies `.uf2` to the mounted volume; host OS must mount it |
| OpenOCD debug probe | OpenOCD + CMSIS-DAP, ST-Link, J-Link, FTDI, etc. | OpenOCD-managed | Yes | Yes | Invokes `openocd` with adapter/target configs; desktop only |

Detailed wire behaviour, limits, and safety notes are in
[docs/backends.md](docs/backends.md).

## Platform support

SWProgrammer is written against portable Qt 6.8+ APIs and endian-safe C++20.
Optional capabilities are detected at build/runtime, so the application builds
and runs even where Qt SerialPort, OpenOCD, or external processes are
unavailable.

| Platform family | Status | Notes |
| --- | --- | --- |
| Windows 10/11 (x86_64, arm64) | Supported desktop target | Serial, UF2, OpenOCD, simulator; Windows packaging and CI workflow configured |
| macOS 12+ with Qt 6.8, 14.4+ with Qt 6.12 (Intel, Apple silicon) | Supported desktop target, verified locally | Build, tests, install, `macdeployqt` deployment, ad-hoc signing, and ZIP packaging verified; DMG script and CI target prepared |
| Linux (x86_64, arm64, riscv64, loongarch64, ppc64le, s390x, …) | Supported desktop target | X11/Wayland; serial via Qt SerialPort; deb/rpm/TGZ recipes; CI workflow builds/tests x86_64 and arm64 |
| FreeBSD / OpenBSD / NetBSD | Source-buildable, community-tested | Same portable core; Qt packages provide serial support; best-effort FreeBSD CI job included |
| Solaris / illumos | Source-buildable with a Qt 6 toolchain | No platform-specific code paths; community support; see platform notes |
| Android (arm64-v8a; other ABIs configurable) | APK verified locally (release, unsigned) + CI | Qt 6.12.1 arm64-v8a APK built and inspected (69.8 MB, 31 translations embedded); adaptive mobile UI, simulator + firmware inspection; USB-OTG serial is not implemented |
| iOS / iPadOS | IPA packaging configured + CI workflow | Info.plist, launch screen, asset catalog, and archive/export script prepared; CI targets an unsigned archive; not built locally. Hardware transports are constrained by iOS |
| HarmonyOS NEXT (arm64-v8a) | HAP packaging configured + self-hosted CI | Qt 6.12+ HarmonyOS toolchain properties and build script; simulator/firmware inspection; not built locally (no OpenHarmony SDK) |
| WebAssembly (Web) | Web packaging configured + CI workflow | Custom shell, PWA manifest, dev server, and wasm build script; not built locally (no wasm kit/Emscripten); simulator + firmware inspection; browser hardware APIs are not wired |
| Embedded Linux / Yocto / Buildroot | Source-buildable | Cross-compile with your Qt 6 target SDK; serial backends work where Qt SerialPort is available |

The exact capability matrix, architecture notes, and verification status are in
[docs/platform-support.md](docs/platform-support.md). Packaging instructions for
every platform are in [docs/packaging.md](docs/packaging.md).

## Languages

English is the source language; 31 translations are included, for 32 UI
languages in total:

Belarusian, Catalan, Czech, Danish, German, Greek, English, Esperanto, Spanish,
Finnish, French, Hungarian, Indonesian, Italian, Japanese, Georgian, Korean,
Dutch, Norwegian Bokmål, Polish, Portuguese, Brazilian Portuguese, Romanian,
Russian, Serbian, Swedish, Thai, Turkish, Ukrainian, Vietnamese, Simplified
Chinese, and Traditional Chinese.

Language selection is live and persisted. Numbers, dates, and durations follow
the selected locale. See [docs/i18n.md](docs/i18n.md) for the glossary, tooling,
and how to add a language.

All 31 catalogs are complete (660 messages each, 20,460 translated entries
total) and compile with `lrelease`; translations are embedded for desktop and
cross builds, including the Android package. The UI was spot-checked in
verbose and non-Latin languages at 320–360 px widths.

| German language picker | Simplified Chinese interface |
| --- | --- |
| ![Language picker in German](docs/screenshots/language-dialog-de.png) | ![Flash page in Simplified Chinese](docs/screenshots/flash-zh-CN.png) |

## Build from source

Prerequisites: CMake 3.22+, a C++20 compiler, and Qt 6.8 LTS or newer with
Core, Gui, Qml, Quick, QuickControls2, QuickLayouts, QuickDialogs2,
QuickShapes, and Concurrent. Qt SerialPort, LinguistTools, and Test are
optional modules (LinguistTools is required to embed translations; Test is
required for the test suite).

```sh
cmake --preset debug
cmake --build build/debug
ctest --test-dir build/debug --output-on-failure
```

Run the app:

```sh
./build/debug/src/swprogrammer          # Linux/BSD
open build/debug/src/swprogrammer.app   # macOS
build\debug\src\swprogrammer.exe        # Windows
```

You can open a firmware image directly:

```sh
./build/debug/src/swprogrammer examples/firmware/demo_blinky.hex
```

With a Qt installation outside `PATH`, pass `-DCMAKE_PREFIX_PATH=/path/to/qt`.
Platform-specific prerequisites, packaging, and cross-compilation are covered
in [docs/development.md](docs/development.md) and [docs/packaging.md](docs/packaging.md).

## Using SWProgrammer

1. **Select a target** on the Flash page (or on the Devices page), and set the
   protocol/baud rate or OpenOCD configs if needed.
2. **Load firmware** with Browse or by dropping a file onto the page.
3. **Review options** (erase, verify, reset) and the session summary.
4. **Flash** with the primary button or Ctrl/Cmd+Enter. Watch progress, speed,
   ETA, and the log; cancel at any time with Esc or Cancel.
5. **Check the result** and revisit sessions on the History page.

The full walkthrough, hardware wiring notes, and troubleshooting are in the
[user guide](docs/user-guide.md). For a zero-hardware trial, choose **Virtual
target** and load one of the synthetic images in
[examples/firmware](examples/firmware/README.md).

### Keyboard shortcuts

| Action | Shortcut |
| --- | --- |
| Open firmware | Ctrl/Cmd+O |
| Rescan targets | Ctrl/Cmd+R |
| Start flashing | Ctrl/Cmd+Enter |
| Cancel flashing | Esc |
| Flash / Devices / History / Settings | Ctrl/Cmd+1 … 4 |
| Shortcut help | F1 |

## Testing and quality

The test suite uses Qt Test and requires no physical hardware:

- firmware parsers for every format, including ELF endianness and UF2 block
  validation;
- STM32 and STK500 protocol sequences against fake serial transports, including
  NACK, verify mismatch, cancellation, and cleanup;
- simulator, UF2 volume, OpenOCD argument, flash engine, and discovery tests;
- application controller flows, settings/theme persistence, history, language
  switching, and translations;
- synthetic example firmware integrity checks.
- UI shell tests that load `Main.qml` in a real `QQuickWindow` and verify
  wheel scrolling on the Flash, Devices, Settings, and History pages, compact
  layouts, and both scrolling dialogs.

The current release passes **14/14 test suites (619 test cases, 1
environment-dependent skip)** in both Debug and Release builds. The 31
translation catalogs are 100% complete and compile cleanly. Screenshots are
generated from the final Release build with the capture harness.

```sh
ctest --test-dir build/debug --output-on-failure
python3 scripts/check-translations.py --compile
tools/capture-screenshots.sh build/release/src/swprogrammer-capture docs/screenshots
```

The offscreen capture tool (`swprogrammer-capture`) renders deterministic
screenshots for visual review; see [docs/development.md](docs/development.md).

### Verification status

- **Verified locally:** desktop Release/Debug builds and all tests on macOS
  arm64 (Qt 6.12.1); macOS install layout, `macdeployqt` deployment, ad-hoc
  signing, and ZIP packaging; Android arm64-v8a release APK built, signed with
  a throwaway local key for installation testing, and inspected with `aapt2`;
  all 31 translation catalogs; all example firmware formats; icon and example
  reproducibility checks.
- **Configured and CI-targeted, not built locally:** Windows, Linux, FreeBSD,
  iOS/iPadOS archive/IPA, HarmonyOS HAP, and WebAssembly builds. Their
  scripts, manifests, and workflows are syntax/config validated; see
  [docs/platform-support.md](docs/platform-support.md) and the verification
  record in [docs/packaging.md](docs/packaging.md).
- **Not exercised in this environment:** flashing physical hardware. The STM32
  and STK500 protocols are tested against protocol-faithful fake transports;
  simulator, UF2 copy, OpenOCD argument construction, and OpenOCD failure
  handling are tested without hardware. Validate on a bench target before
  production use.

## Project layout

```
src/core/       Portable firmware, device, transport, backend, and engine library
src/app/        AppController, settings, themes, localization, history, models
src/qml/        Adaptive QML interface (components, pages, dialogs)
src/main.cpp    Application entry point
tests/          Qt Test suites
i18n/           Qt Linguist translation catalogs
packaging/      Android, iOS, HarmonyOS, desktop, and web packaging inputs
cmake/          Platform and install/CPack helpers
scripts/        Packaging, asset generation, and translation tooling
resources/      Application icon and platform icon exports
examples/       Synthetic firmware images for safe evaluation
docs/           Architecture, design, API, backend, packaging, platform, and i18n docs
```

Read [docs/architecture.md](docs/architecture.md) for module boundaries and
threading, [docs/design.md](docs/design.md) for the visual language and
interaction rules, and [docs/qml-api.md](docs/qml-api.md) for the QML contract.

## Known limitations

- Mobile, HarmonyOS, and Web builds are packaged and buildable, but hardware
  flashing transports on those platforms are limited by OS/Qt capabilities:
  Qt SerialPort is a desktop module, iOS restricts direct USB access, and
  browsers do not expose USB serial without a dedicated JavaScript bridge.
  Those builds provide the simulator and firmware inspection; the capability
  matrix in [docs/platform-support.md](docs/platform-support.md) spells this
  out.
- The STM32 backend implements the AN3155 UART bootloader, not USB DFU or
  SWD/JTAG. Use OpenOCD for SWD/JTAG.
- The AVR backend targets classic STK500v1/optiboot bootloaders, not
  STK500v2, XMEGA, UPDI, or SPI/USBasp programmers.
- UF2 and OpenOCD rely on the host OS mounting the volume or on a local
  OpenOCD installation; neither works in a browser or on iOS.
- The example firmware images are synthetic test patterns, not bootable
  applications.
- The Android release APK built here is unsigned; an installable copy for local
  testing is signed with a throwaway debug key. Sign with your own keystore for
  distribution.
- CI workflows, iOS/HarmonyOS/Web builds, and Windows/Linux/BSD packages are
  configured and statically validated but were not run in the development
  environment.

## Contributing

Contributions are welcome: bug reports, hardware/protocol support, translations,
packaging, and platform testing. Start with [CONTRIBUTING.md](CONTRIBUTING.md)
and [docs/development.md](docs/development.md).

## License

SWProgrammer is released under the MIT License. See [LICENSE](LICENSE) and
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). Qt is a trademark of The Qt
Company Ltd. and/or its subsidiaries.
