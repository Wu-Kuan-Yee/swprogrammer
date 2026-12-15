# Architecture

SWProgrammer is a single Qt 6 / QML application with a small, testable C++ core.
The design favours predictable behaviour over clever abstractions: the UI is
declarative, all hardware access happens on worker threads, and every protocol
backend can be exercised without physical hardware.

## Layers

```
┌──────────────────────────────────────────────────────────────────────┐
│ QML UI (src/qml)                                                     │
│   Main.qml, pages/, components/, dialogs/                            │
│   Binds to the `app` and `theme` context properties.                 │
├──────────────────────────────────────────────────────────────────────┤
│ Application layer (src/app)                                          │
│   AppController, Settings, ThemeManager, LanguageManager,            │
│   HistoryStore, LogModel, main.cpp                     │
│   Owns UI state, persistence, async loading, and session history.    │
├──────────────────────────────────────────────────────────────────────┤
│ Core library (src/core)                                              │
│   firmware/    BIN, Intel HEX, Motorola S-record, UF2, ELF parsing   │
│   checksum/    CRC-32 and SHA-256                                    │
│   devices/     Device descriptors and discovery                      │
│   transport/   ByteTransport interface and Qt SerialPort adapter     │
│   backends/    Simulator, STM32 UART, AVR STK500, UF2, OpenOCD       │
│   flash/       FlashEngine (worker thread orchestration)             │
└──────────────────────────────────────────────────────────────────────┘
```

The core library has no dependency on QML or GUI classes. It only links
`Qt6::Core` and, when available, `Qt6::SerialPort`; serial protocol logic is
kept behind the `ByteTransport` interface so it builds and tests on platforms
without Qt Serial Port support.

## Data flow

### Device scan

1. `AppController` runs `DeviceDiscovery::scan()` on a worker thread through
   `QtConcurrent`, triggered by a timer, a page action, or a settings change.
2. Discovery enumerates serial ports, mounted UF2 volumes, and the OpenOCD
   executable. It never opens a port, toggles a control line, or mounts a
   volume.
3. Results are converted to plain maps for QML. The currently selected target
   is preserved by stable `DeviceDescriptor::id`; if it disappeared, the
   controller falls back to another real target or the virtual target.

### Firmware loading

1. `FirmwareLoader` validates and parses a single file into normalized,
   non-overlapping memory segments. Raw binaries receive the user-selected
   load address; HEX, SREC, UF2, and ELF files carry their own addresses.
2. The loader also computes SHA-256 and CRC-32, and preserves original file
   bytes for container formats (UF2).
3. The controller loads asynchronously, discards stale completions using a
   generation counter, and exposes metadata to QML.

### Flashing

1. `AppController::startFlash()` validates the target/image combination, builds
   a `FlashRequest`, and hands the request to `FlashEngine`; a history entry is
   recorded in memory and persisted when the session finishes.
2. `FlashEngine` creates the selected backend and runs it on a dedicated
   `QThread`. Backends report `FlashProgress` and `LogEntry` callbacks; the
   engine forwards them to the GUI thread as queued signals.
3. Cancellation is an atomic flag checked by backends between chunks. A
   cancelled transfer still closes the transport and returns a structured
   result.
4. On completion, the controller updates UI state, persists a history entry
   through `HistoryStore`, and emits summary signals. History writes are atomic
   (`QSaveFile`) and capped to a bounded number of entries.

Device discovery and firmware loading never race with flashing: controls are
disabled while a session is active, and the controller guards mutating setters.

## Core modules

| Module | Responsibility | Key types |
| --- | --- | --- |
| `core/firmware` | Format detection, parsing, segment normalization, hashing | `FirmwareImage`, `FirmwareLoader` |
| `core/checksum` | CRC-32/ISO-HDLC and SHA-256 helpers | `crc32`, `sha256` |
| `core/devices` | Device model, serial/UF2/OpenOCD/simulator discovery | `DeviceDescriptor`, `DeviceDiscovery` |
| `core/transport` | Blocking byte-stream abstraction and serial implementation | `ByteTransport`, `SerialTransport` |
| `core/backends` | Protocol implementations and capability metadata | `FlashBackend`, `Stm32SerialBackend`, `Stk500Backend`, `Uf2Backend`, `OpenOcdBackend`, `SimulatorBackend`, `BackendRegistry` |
| `core/flash` | Worker-thread execution, cancellation, signal marshalling | `FlashEngine`, `FlashRequest`, `FlashResult` |

## Protocol backends

See [backends.md](backends.md) for wire-level details, safety behaviour, and
known limits. Backends are intentionally small and synchronous; the engine owns
threading. Each backend:

- declares capabilities (`erase`, `verify`, `reset`) and image constraints;
- validates the image before opening any transport;
- reports progress with a monotonic overall fraction and phase fraction;
- checks cancellation between bounded chunks;
- always releases the port/process/volume on every return path;
- returns localized, actionable errors.

The supplied `SimulatorBackend` implements the same contract as real hardware
and is used for UI development, documentation screenshots, and end-to-end tests.

## Application layer

- **Settings** wraps `QSettings` and centralizes keys/defaults. Appearance,
  language, flashing defaults, and OpenOCD configuration are persisted across
  sessions.
- **ThemeManager** resolves the Auto/Light/Dark appearance mode, tracks the
  system colour scheme, and exposes semantic colour, spacing, radius, and type
  tokens to QML. No QML component hard-codes palette colours.
- **LanguageManager** loads embedded Qt translations for the selected locale,
  installs Qt's own base translations when present, updates `QLocale`, and
  triggers `QQmlEngine::retranslate()`. Models recompute localized fields on
  `languageChanged`.
- **HistoryStore** is the history list model and persists completed, failed,
  and cancelled sessions as JSON in `QStandardPaths::AppDataLocation`. It is
  independent of the UI.
- **AppController** is the single QML facade. Its complete public contract is
  documented in [qml-api.md](qml-api.md).

## UI layer

`Main.qml` hosts the adaptive shell (sidebar, icon rail, or bottom navigation),
page stack, global shortcuts, drag-and-drop target, toast overlay, and dialogs.
Pages and components are reusable QML files in the `SWProgrammer` module; the
visual language is specified in [design.md](design.md).

## Threading and performance

- No serial I/O, file parsing, hashing, or process execution runs on the GUI
  thread.
- Progress is throttled by the engine/backends to roughly 20–30 updates per
  second; QML never receives per-byte signals.
- Firmware hashing and parsing operate on bounded chunks with defensive limits
  (default maximum input 256 MiB) and overflow-checked address arithmetic.
- Rust-style unsafe casts are avoided in parsers; multi-byte fields are decoded
  with `qFromLittleEndian` / `qFromBigEndian`, keeping the code portable to
  both little- and big-endian targets.
- The log model is capped (5,000 entries) and the history file is capped (200
  entries) to bound memory and disk use.
- QML uses lightweight vector shapes, text, and rectangles; the only animation
  is short, functional state transitions that respect the reduced-motion
  setting.

## Platform strategy

The codebase is standard C++20 plus Qt 6.8+ APIs supported on all Qt target
platforms. Optional capabilities are detected at configure time:

- `Qt6::SerialPort` enables UART bootloader transports. When absent, the
  application still builds and runs with simulator, UF2, and OpenOCD targets
  where the platform permits them.
- `OpenOCD` is an external executable discovered at runtime; it is optional and
  absent on mobile/Web builds.
- `Qt6::LinguistTools` is optional at build time; without it the app builds
  with the English source strings and any precompiled catalogs.
- Android, iOS/iPadOS, HarmonyOS NEXT, and Web packages are produced from the
  same CMake project using platform presets and the files in `packaging/`.

See [platform-support.md](platform-support.md) for the support matrix and
capability differences across platforms.

