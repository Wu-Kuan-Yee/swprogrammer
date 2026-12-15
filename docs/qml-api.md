# QML API contract

`main.cpp` exposes two context properties to QML: `app` (`AppController`) and
`theme` (`ThemeManager`). The QML module URI is `SWProgrammer`; `Main.qml` is
the root `ApplicationWindow`.

This contract is stable while UI and application layers are developed in
parallel. Additive changes are allowed; renames require coordinating with the
UI owner. Method signatures and property names live in
`src/app/appcontroller.h` and `src/app/thememanager.h`.

## `app` — AppController

### Target selection

| Member | Type | Notes |
| --- | --- | --- |
| `devices` | list of maps | Each map: `id`, `name`, `detail`, `transport` (`serial`/`uf2`/`openocd`/`simulator`), `portName`, `boardId`, `vendorId`, `productId`, `available`, `suggestedProtocol`, `toolPath`. |
| `scanning` | bool | True while a background scan runs. |
| `selectedDeviceId` | string (read/write) | Stable target id. |
| `selectedDevice` | map (read-only) | Empty map when none. |
| `protocol` | string (read/write) | `simulator`, `stm32`, `stk500`, `uf2`, or `openocd`. |
| `protocolOptions` | list of strings | Valid protocols for the selected transport. Serial offers `stm32`/`stk500`; others one entry. |
| `selectDevice(id)` | method | Selects a target, applies its suggested protocol, returns success. |
| `scanDevices()` | method | Requests an asynchronous rescan. |

### Connection and flash options

| Member | Type | Notes |
| --- | --- | --- |
| `eraseBeforeWrite` | bool (read/write) | Persisted. |
| `verifyAfterWrite` | bool (read/write) | Persisted. |
| `resetAfterFlash` | bool (read/write) | Persisted. |
| `baudRate` | int (read/write) | Persisted; one of `baudRates`. |
| `baudRates` | list of ints | e.g. 115200, 230400, 460800, 921600, 57600, 38400, 19200, 9600. |
| `openOcdAdapter` | string (read/write) | Persisted; default `interface/cmsis-dap.cfg`. |
| `openOcdTarget` | string (read/write) | Persisted; default `target/stm32f4x.cfg`. |
| `openOcdTransport` | string (read/write) | `swd` or `jtag`; persisted. |
| `openOcdTransports` | list of strings | `["swd", "jtag"]`. |
| `openOcdExecutable` | string (read/write) | Persisted; empty = auto-detect. |
| `openOcdDetectedPath` | string (read-only) | Resolved executable path or empty. |
| `openOcdAvailable` | bool (read-only) | True when OpenOCD was found. |

### Firmware

| Member | Type | Notes |
| --- | --- | --- |
| `firmwareLoaded` | bool | |
| `firmwareLoading` | bool | Async read/hash/parse in progress. |
| `firmwareName` | string | Basename only (safe for display). |
| `firmwarePath` | string | Full source path; use for tooltips only. |
| `firmwareFormat` | string | `raw`, `intel-hex`, `srec`, `uf2`, `elf`. |
| `firmwareSize` | int | Payload bytes across segments. |
| `firmwareSha256` | string | Lowercase hex. |
| `firmwareCrc32` | string | `0x` + 8 uppercase hex digits. |
| `firmwareEntryPoint` | string | Hex string or empty. |
| `firmwareSegments` | list of maps | `{addressHex, endHex, size}` sorted by address. |
| `firmwareIsRaw` | bool | True when a raw binary; enables raw base address input. |
| `firmwareError` | string | Localized load error or empty. |
| `rawBaseAddressText` | string (read-only) | Normalized `0x...` representation. |
| `setRawBaseAddress(text)` | method → bool | Parses hex (with optional `0x`); on success reloads raw image metadata and returns true. On failure emits a toast and leaves state unchanged. |
| `loadFirmware(path)` | method | Async load. |
| `loadFirmwareFromUrl(url)` | method | Handles `file://` URLs from FileDialog/DropArea. |
| `clearFirmware()` | method | Removes the selected image. |

### Validation and capabilities

| Member | Type | Notes |
| --- | --- | --- |
| `canErase`, `canVerify`, `canReset` | bool | Reflect backend capabilities; disable unsupported option rows. |
| `firmwareCompatible` | bool | Image accepted by selected backend (e.g. UF2 requires `.uf2`). |
| `validationMessage` | string | Localized explanation when not ready; empty when ready. |
| `readyToFlash` | bool | Target + compatible firmware + not running. |

### Flash session

| Member | Type | Notes |
| --- | --- | --- |
| `flashState` | string | `idle`, `running`, `success`, `failed`, `cancelled`. |
| `phase` | string | `idle`, `preparing`, `erasing`, `writing`, `verifying`, `resetting`, `completed`, `failed`, `cancelled`. |
| `progress` | real | Overall 0..1. |
| `phaseProgress` | real | Current phase 0..1. |
| `indeterminate` | bool | Show busy indicator instead of percentage. |
| `bytesDone`, `bytesTotal` | int | Transfer counters. |
| `speedBytesPerSecond` | real | 0 when unknown. |
| `etaSeconds` | int | -1 when unknown. |
| `speedHistory` | list of reals | Recent throughput samples in bytes/s (bounded, ~40 entries) for the sparkline. |
| `flashError` | string | Localized failure detail. |
| `flashDurationMs` | int | Last completed session duration. |
| `lastBytesWritten` | int | Last completed session byte count. |
| `logCount` | int | Number of log entries; increments to drive auto-scroll. |
| `logModel` | list model (read-only) | Roles: `level` (`debug`/`info`/`success`/`warning`/`error`), `message`, `timeText`. |
| `startFlash()` | method → bool | Starts a session; ignores invalid requests. |
| `cancelFlash()` | method | Requests cancellation. |
| `copyLog()` | method | Copies the formatted session log; emits a toast. |
| `copyText(text)` | method | Copies text; emits a toast. |

State resets to `idle` when target/firmware/options change after a completed,
failed, or cancelled session. Changing controls while running is blocked in the
UI and guarded in the controller. `startFlash()` from success/failed/cancelled
starts a new session with the current selections.

### History

| Member | Type | Notes |
| --- | --- | --- |
| `historyModel` | list model (read-only) | Roles: `entryId`, `firmwareName`, `targetName`, `backend`, `status` (`success`/`failed`/`cancelled`), `timestampIso`, `whenText`, `durationMs`, `durationText`, `sizeText`, `format`, `sha256`, `sha256Short`, `error`, `erase`, `verify`, `reset`, `baudRate`. |
| `historyCount` | int | Entry count. |
| `clearHistory()` | method | Clears persisted history. |

### Localization

| Member | Type | Notes |
| --- | --- | --- |
| `languages` | list of maps | `{code, nativeName, englishName}` sorted by English name. `code` is a locale key matching translation files (e.g. `zh_CN`, `pt_BR`, `en`). |
| `language` | string (read/write) | Setting this applies the language immediately and persists it. |
| `languageRevision` | int | Increments on language change. Bindings that call JS helper functions containing `qsTr()` should reference `app.languageRevision` to force re-evaluation (or use literal `qsTr()` in the binding). |

### Platform and build info

| Member | Type | Notes |
| --- | --- | --- |
| `appVersion` | string | e.g. `0.1.0`. |
| `qtVersion` | string | Runtime Qt version. |
| `buildArch` | string | CPU architecture. |
| `platformName` | string | OS/product name. |
| `isMobile` | bool | Android, iOS/iPadOS, or HarmonyOS. |
| `isMac` | bool | macOS/iOS/iPadOS. |
| `shortcutModifier` | string | `⌘` on Apple platforms, `Ctrl` otherwise. |

### Other actions and signals

- `resetSettings()` — restores appearance, language, flashing defaults, and
  OpenOCD settings to defaults; keeps history and current firmware; shows a
  toast.
- `toastRequested(message)` signal — transient confirmation/error text emitted
  by controller actions.
- Grouped `NOTIFY` signals: `devicesChanged`, `scanningChanged`,
  `selectionChanged`, `optionsChanged`, `firmwareChanged`, `validationChanged`,
  `flashStateChanged`, `progressChanged`, `logCountChanged`,
  `historyCountChanged`, `languageChanged`.

## `theme` — ThemeManager

All colour and metric tokens are listed in [design.md](design.md). Binding
names:

- Colours: `bg`, `surface`, `surfaceAlt`, `surfaceHover`, `surfaceActive`,
  `border`, `borderStrong`, `textPrimary`, `textSecondary`, `textMuted`,
  `accent`, `accentHover`, `accentPressed`, `onAccent`, `accentSoft`,
  `accentText`, `success`, `successSoft`, `warning`, `warningSoft`, `danger`,
  `dangerSoft`, `focusRing`, `logBackground`, `logText`, `logMuted`, `overlay`,
  `shadow`.
- Appearance: `mode`, `effectiveMode`, `isDark`, `accentName`, `accentSwatches`,
  `density`, `textSize`, `reduceMotion`, `motionDuration`, `motionFast`,
  `monoFontFamily`.
- Metrics: `spaceXs`…`space2xl`, `pagePadding`, `cardPadding`, `sectionGap`,
  `controlHeight`, `buttonHeight`, `inputHeight`, `touchTarget`, `rowMinHeight`,
  `iconSm`…`iconXl`, `radiusSm`…`radiusPill`.
- Type: `fontDisplay`, `fontTitle`, `fontSection`, `fontBody`, `fontButton`,
  `fontSmall`, `fontCaption`, `fontMono`.

Writable appearance properties persist automatically. Light/dark/accent changes
notify the palette; density/text-size/reduced-motion changes notify metrics and
fonts. Reduced motion sets motion durations to 0.

## QML module layout

```
src/qml/
  Main.qml                 ApplicationWindow, shell, shortcuts, dialogs, toast
  components/              Reusable controls, icons, cards, rows, progress
  pages/                   FlashPage, DevicesPage, HistoryPage, SettingsPage
  dialogs/                 LanguageDialog, ShortcutsDialog, HistoryDetailDialog,
                           ConfirmDialog, AboutDialog
```

New QML files are picked up automatically by the build. Keep `Main.qml` as the
only top-level QML file; use `pragma ComponentBehavior: Bound` where useful.

