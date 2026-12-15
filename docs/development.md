# Development guide

## Prerequisites

| Requirement | Version / notes |
| --- | --- |
| C++ compiler | C++20: MSVC 2022, Clang 15+, GCC 11+ |
| CMake | 3.22 or newer (presets require 3.22+) |
| Qt | 6.8 LTS or newer (Qt 6.12+ for HarmonyOS NEXT). Official Qt SDKs include the required modules. |
| Qt modules | Core, Gui, Qml, Quick, QuickControls2, QuickLayouts, QuickDialogs2, QuickShapes, Concurrent; optional: SerialPort, LinguistTools, Test |
| Build tool | Ninja recommended; Makefiles, Xcode, and Visual Studio generators also work |
| Python | 3.9+ for translation and asset helper scripts (optional for building) |
| Platform tools | Android SDK/NDK + JDK for APK; Xcode for iOS/iPadOS; DevEco/HarmonyOS SDK + hvigor for HAP; Emscripten for WebAssembly |

Platform-specific instructions and packaging are in
[packaging.md](packaging.md); the support matrix is in
[platform-support.md](platform-support.md).

## Configure, build, and test

With Qt on `PATH` (or `CMAKE_PREFIX_PATH` pointing at your Qt installation):

```sh
cmake --preset debug
cmake --build build/debug
ctest --test-dir build/debug --output-on-failure
```

Release build:

```sh
cmake --preset release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
```

If you use a custom Qt installation:

```sh
cmake -S . -B build/local -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/gcc_64
cmake --build build/local
ctest --test-dir build/local --output-on-failure
```

Run the app:

```sh
./build/debug/src/swprogrammer          # Linux/BSD
open build/debug/src/swprogrammer.app   # macOS
build\debug\src\swprogrammer.exe        # Windows
```

The app can be started with a firmware path:

```sh
./build/debug/src/swprogrammer examples/firmware/demo_blinky.hex
```

### Optional modules

- Without `Qt6::SerialPort`, the project still builds; serial targets are
  hidden and simulator, UF2, and OpenOCD targets remain available. Configure
  with `-DSWP_ENABLE_SERIAL_PORT=OFF` to force this mode.
- Without `Qt6::LinguistTools`, `.ts` catalogs are not compiled; the app uses
  English source strings. Configure with `-DSWP_ENABLE_TRANSLATIONS=OFF` to
  skip translation compilation.
- `SWP_BUILD_TESTS=OFF` disables tests and the development capture harness for
  packaged builds.

## Repository layout

```
src/core/        Portable core library: firmware, checksums, devices, transports, backends, engine
src/app/         Qt application layer: AppController, settings, themes, language, history, models
src/qml/         QML UI module (Main.qml, components, pages, dialogs)
src/main.cpp     Application entry point
tools/           Development-only tools (offscreen screenshot capture)
tests/           Qt Test suites (auto-discovered by tests/CMakeLists.txt)
i18n/            Qt Linguist .ts catalogs
resources/icons/ App icon and platform icon exports
examples/        Synthetic firmware images for trying the app safely
packaging/       Android, iOS, HarmonyOS, desktop, and Web packaging inputs
cmake/           Platform and install/CPack helpers
scripts/         Packaging, asset generation, and translation tooling
docs/            Architecture, design, backend, packaging, platform, and i18n docs
```

## Coding standards

### C++

- C++20, Qt 6.8+ APIs; avoid compiler-specific extensions. `QT_NO_CAST_FROM_ASCII`
  is not forced, but prefer `QStringLiteral`/`QLatin1String` in hot paths.
- 4-space indentation, Allman braces, left-aligned pointers; see
  [.clang-format](../.clang-format).
- Use `quint8`/`quint16`/`quint32`/`quint64` for wire formats and addresses.
  Decode multi-byte fields with `qFromLittleEndian`/`qFromBigEndian` or
  explicit shifts; never rely on host endianness or unaligned casts.
- Check all arithmetic on untrusted file data for overflow before allocation
  or indexing. Parsers must reject malformed input with a clear error instead
  of crashing or hanging.
- Keep blocking I/O, parsing, hashing, process execution, and device scanning
  off the GUI thread.
- No exceptions across public core/backend boundaries. Return `FlashResult` or
  fill error fields; destructors must not throw.
- Backends own no threads; `FlashEngine` orchestrates them on its worker.
  Always close transports/processes on every return path.
- User-visible C++ strings use `tr()` or `QCoreApplication::translate()` with a
  stable context; technical log lines may include hardware output verbatim.
- Include `SPDX-License-Identifier: MIT` headers in new source files.

### QML

- Use `theme` tokens for all colours, spacing, radii, and font sizes; no
  hard-coded palette values in components.
- All visible text uses literal `qsTr("...")`. Add `//:` translator comments for
  ambiguous terms. Avoid `%n` plural forms.
- Use `pragma ComponentBehavior: Bound` where it improves type safety. Avoid
  `import SWProgrammer` inside the module (the same files are loaded under a
  preview URI by the capture tool); use relative imports.
- Keep animations short (≤ 180 ms) and honour `theme.motionDuration` (0 when
  reduced motion is enabled).
- Every interactive control must be keyboard accessible, expose an accessible
  name/role, show a visible focus ring, and have a touch target of at least
  44 px. Icon-only buttons require tooltips.
- Do not rely on hover for essential actions; touch, pen, and keyboard must all
  work.
- Avoid layout loops, per-frame JavaScript work, and unbounded `Repeater`
  delegates. Use `ListView` for history, logs, and language choices.

### Tests

Tests are Qt Test executables named `tests/tst_*.cpp` and discovered
automatically (re-run CMake if you add a new file). `tests/tst_ui_*.cpp` files
load the real `Main.qml` module in a `QQuickWindow` and are built with Qt Quick
and the QML module (see `tests/CMakeLists.txt`). Use:

- `QSignalSpy`/`QTRY_VERIFY_WITH_TIMEOUT` for asynchronous controller and engine
  behavior; never sleep on the GUI thread in a loop.
- Temporary directories (`QTemporaryDir`) and temporary `Settings`/`HistoryStore`
  files instead of the user's real configuration or history.
- A `ByteTransport` test double that implements the wire protocol for serial
  backends; no physical hardware is required.
- `TestMode`/offscreen (`QT_QPA_PLATFORM=offscreen`, `QT_QUICK_BACKEND=software`)
  for app-layer tests; CTest sets these automatically.

Coverage expectations:

- Firmware formats: valid inputs, out-of-order records, every checksum error,
  truncation, overlap, overflow, entry point, segment merging, ELF 32/64-bit
  and both endiannesses, UF2 block validation and main-flash filtering.
- Serial backends: full success sequence, each option toggled, no response,
  NACK, verify mismatch, cancellation, transport cleanup.
- Runtime: progress monotonicity, cancellation latency, thread lifecycle,
  signal ordering, simulator speed handling, UF2 volume handling, OpenOCD
  argument construction and missing-executable errors.
- App layer: firmware loading async, target/protocol selection, capabilities,
  validation messages, raw address parsing, simulator success/cancel/history
  persistence, language switching, settings persistence, reset defaults.
- UI shell: vertical wheel scrolling on the Flash, Devices, Settings, and
  History pages at desktop and compact sizes, scrollbar visibility, and
  scrolling inside the shortcuts and history-detail dialogs. Qt Quick
  `ScrollView` derives its scrollable `contentHeight` from the content item's
  `implicitHeight`; page content roots must therefore set `implicitHeight`, not
  only `height`.

Run the UI shell tests on their own with
`ctest --test-dir build/release -R tst_ui_shell --output-on-failure`. When
injecting synthetic wheel events, advance `QWheelEvent::timestamp()` for each
event: `QQuickFlickable` ignores repeated wheel events that share a timestamp.

## Visual review and screenshots

The development-only capture harness renders the real QML + controllers
offscreen and saves PNGs. It is built when tests are enabled:

```sh
cmake --build build/debug --target swprogrammer-capture
QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
  ./build/debug/src/swprogrammer-capture \
  --scenario flash-idle --theme light --language en --size 1440x900 \
  --out /tmp/swp/flash-light.png
```

Scenarios: `flash-idle`, `flash-running`, `flash-success`, `history`,
`history-detail`, `devices`, `settings`, `language`, `shortcuts`. Overrides: `--page`,
`--dialog language|shortcuts|history|none`, `--flash none|running|success|history`,
`--size WxH`, `--theme auto|light|dark`, `--accent blue|teal|indigo|amber`,
`--density comfortable|compact`, `--text-size normal|large`, `--language CODE`,
`--firmware PATH`, `--wait-ms N`. The tool uses temporary settings and history,
so it never touches the user's profile.

It relies on the root `Main.qml` exposing `currentPage`, `navigate(page)`,
`openLanguageDialog()`, and `openShortcutsDialog()`. The harness always selects
the virtual target, so captures contain no host-specific device names or paths.
On native platforms the harness parks the pointer in a screen corner before
capturing so hover tooltips (for example, firmware path tooltips) do not open
in screenshots.

Regenerate the documentation screenshot set with:

```sh
tools/capture-screenshots.sh build/release/src/swprogrammer-capture docs/screenshots
```

Desktop screenshots are rendered offscreen at exactly 1440x900. Compact
screenshots prefer the native renderer (when a display is available) and are
downscaled from Retina 2x captures; the offscreen software renderer can show
`QtQuick.Shapes` clipping edge cases near the compact bottom bar, which is a
backend limitation rather than a QML layout bug. Set
`SWP_CAPTURE_OFFSCREEN=1` to force offscreen rendering in headless
environments.

Review at least:

- `1440x900` light and dark (expanded sidebar, two-column Flash workspace)
- `1024x768` (medium icon rail, single column)
- `390x844` and `360x640` (compact bottom navigation, stacked session card)
- verbose languages (German, Russian) and non-Latin scripts at 360 px
- progress, success, failure/cancel, history, devices, settings, language
  picker, shortcuts dialog

## Translations

`i18n/*.ts` catalogs are compiled by CMake and embedded as
`qrc:/i18n/swprogrammer_<code>.qm` when LinguistTools is available. See
[i18n.md](i18n.md) for the full workflow, glossary, and checks.

## Adding a flash backend

1. Add a `BackendKind` value and stable key in `core/backends/backendkind.*`.
2. Implement `FlashBackend` (`capabilities`, `supportsImage`, `flash`) in a new
   header/source pair; declare it in `BackendRegistry::create()`.
3. For serial backends, accept an injectable `TransportFactory` so tests can
   use a fake `ByteTransport`; keep protocol I/O in bounded chunks and check
   cancellation between them.
4. Add discovery support in `DeviceDiscovery` and map a protocol key in
   `AppController::protocolOptions()`.
5. Write a protocol-faithful fake-transport test suite and document wire
   details, safety limits, and failure modes in [backends.md](backends.md).
6. Add translated user-facing errors/log strings, then update catalogs.

## Release checklist

1. All CI jobs and local tests pass; translations check with `--compile`.
2. Version updated in `CMakeLists.txt` (and `CHANGELOG.md`).
3. Screenshots refreshed via the capture harness.
4. Packaging artifacts verified per platform (see [packaging.md](packaging.md)).
5. Tag `vX.Y.Z`; archives and installers attached to the release.
6. Verify `git status` is clean and no generated or local files are tracked.

## Git conventions

- The repository uses `main` as its default branch. Feature branches are
  short-lived and rebased before merge.
- Commit messages are English, imperative, prefixed by a Conventional Commits
  type (`feat`, `fix`, `docs`, `test`, `build`, `ci`, `refactor`, `chore`,
  `perf`), optionally with a scope.
- Commit author/committer identity comes from `git config`; do not add
  co-author or generator footers.
- Never commit build directories, generated `.qm` files, signing material,
  editor metadata, OS junk, or machine-specific paths. `.gitignore` and
  `.gitattributes` cover common toolchains; extend them when a new tool is
  introduced.
- Keep generated binary assets small and justified. Do not use Git LFS for
  source or icons; firmware examples are synthetic and small.
