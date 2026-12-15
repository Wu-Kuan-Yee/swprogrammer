# Interface design

SWProgrammer is a utility that people reach for between compile and test runs.
The interface is therefore quiet, dense enough for experts, and explicit about
state: what is selected, what will happen, and what actually happened. There
are no decorative gradients, glass effects, animated backgrounds, or
non-functional illustrations.

## Principles

1. **Calm, technical clarity.** Neutral surfaces, one accent colour, clear
   typographic hierarchy, semantic status colours. Colour is used for state and
   actions, not ornament.
2. **One primary action.** The Flash screen has exactly one prominent action:
   `Flash firmware`. Secondary actions are outlined or ghost buttons.
3. **State is never ambiguous.** Target, protocol, firmware, options, progress,
   verification, and errors are always visible in text, not only by colour or
   icon. Status colours are paired with icons and labels.
4. **Adaptive by construction.** Sidebar, icon rail, or bottom navigation;
   single- or two-column flash workspace; dialogs become sheets on compact
   windows. No fixed pixel canvas assumptions.
5. **Input-agnostic.** Every action works with mouse, touch, pen, or keyboard.
   Touch targets are at least 44 px; focus rings are always visible; shortcuts
   are discoverable from a help dialog and reflected in tooltips.
6. **Restrained motion.** Only short state transitions (≤ 180 ms) and progress
   updates. Everything respects the "Reduce motion" setting.

## Brand

- **Name:** SWProgrammer
- **Mark:** a compact chip outline with a write/bolt stroke, used at small sizes
  in the shell and as the platform application icon.
- **Tone:** precise, neutral, friendly; no exclamation marks in status copy.
- **Typography:** system UI font (`QFontDatabase::systemFont(GeneralFont)`);
  monospace system font for hashes, addresses, logs, and file sizes. No
  downloaded fonts.

## Design tokens (ThemeManager)

All values are exposed by the `theme` context object. Components must not
hard-code colours; use tokens so Light/Dark and accent changes propagate
instantly. Sizes are in Qt device-independent pixels.

### Modes and preferences

| Property | Type | Values | Default |
| --- | --- | --- | --- |
| `mode` | string | `auto`, `light`, `dark` | `auto` |
| `effectiveMode` | string (read-only) | `light`, `dark` | follows system |
| `isDark` | bool (read-only) | | resolved |
| `accentName` | string | `blue`, `teal`, `indigo`, `amber` | `blue` |
| `accentSwatches` | list (read-only) | `[{id, color}]` for the four accents in the current mode | |
| `density` | string | `comfortable`, `compact` | `comfortable` |
| `textSize` | string | `normal`, `large` | `normal` |
| `reduceMotion` | bool | | follows system where detectable, else `false` |
| `motionDuration` | int (read-only) | ms; `0` when reduced | 160 |
| `motionFast` | int (read-only) | ms; `0` when reduced | 90 |
| `monoFontFamily` | string (read-only) | platform fixed-width family | |

### Colour roles

| Role | Light intent | Dark intent |
| --- | --- | --- |
| `bg` | cool off-white app canvas (#F3F5F8) | near-black blue-grey (#0E1319) |
| `surface` | white cards (#FFFFFF) | raised slate (#151C25) |
| `surfaceAlt` | subtle fill (#EEF2F6) | subtle fill (#1B2430) |
| `surfaceHover` | hover fill (#F1F4F8) | hover fill (#202B39) |
| `surfaceActive` | pressed/selected fill (#E9EEF5) | pressed/selected fill (#263344) |
| `border` | hairline (#DCE3EB) | hairline (#2A3544) |
| `borderStrong` | stronger hairline (#C5CFDB) | stronger hairline (#3C4A5E) |
| `textPrimary` | near-black (#17212C) | near-white (#EDF2F8) |
| `textSecondary` | slate (#566273) | cool grey (#A6B2C2) |
| `textMuted` | muted slate (#7C8897) | muted grey (#7C899A) |
| `accent` | interactive fill (default blue #1F5FEB) | interactive fill (default blue #2F6FE4) |
| `accentHover` | hover fill | hover fill |
| `accentPressed` | pressed fill | pressed fill |
| `onAccent` | white text on accent | white text on accent |
| `accentSoft` | tinted accent background | tinted accent background |
| `accentText` | accent-coloured text/icon on surfaces | lighter accent for text on dark |
| `success`, `successSoft` | green / tint | light green / dark tint |
| `warning`, `warningSoft` | amber / tint | light amber / dark tint |
| `danger`, `dangerSoft` | red / tint | light red / dark tint |
| `focusRing` | visible focus outline (accent-derived) | visible focus outline |
| `logBackground`, `logText`, `logMuted` | console surface/text | console surface/text |
| `overlay` | modal scrim | modal scrim |
| `shadow` | subtle dialog shadow | darker dialog shadow |

Accent fills must maintain at least 4.5:1 contrast with `onAccent` for button
labels in both modes. Semantic colours must be legible on `surface` and
`surfaceSoft` variants.

### Metrics

Vary with `density`; type sizes vary with `textSize` (normal → large ≈ +15%).

| Token | Comfortable | Compact |
| --- | --- | --- |
| `spaceXs` / `spaceSm` / `spaceMd` / `spaceLg` / `spaceXl` / `space2xl` | 4 / 8 / 12 / 16 / 24 / 32 | same |
| `pagePadding` | 28 | 20 |
| `cardPadding` | 20 | 16 |
| `sectionGap` | 16 | 12 |
| `controlHeight` | 40 | 36 |
| `buttonHeight` | 44 | 38 |
| `inputHeight` | 40 | 36 |
| `touchTarget` | 44 | 44 |
| `rowMinHeight` | 48 | 42 |
| `iconSm` / `iconMd` / `iconLg` / `iconXl` | 16 / 20 / 24 / 32 | same |
| `radiusSm` / `radiusMd` / `radiusLg` / `radiusPill` | 6 / 10 / 14 / 999 | same |

Font pixel sizes (normal / large):

| Token | Normal | Large |
| --- | --- | --- |
| `fontDisplay` | 30 | 34 |
| `fontTitle` | 24 | 28 |
| `fontSection` | 16 | 18 |
| `fontBody` | 14 | 16 |
| `fontButton` | 14 | 16 |
| `fontSmall` | 13 | 15 |
| `fontCaption` | 12 | 14 |
| `fontMono` | 13 | 15 |

Use `Font.DemiBold` for titles/buttons, `Font.Medium` for labels, and regular
weight for body copy. Avoid more than four type sizes on one screen.

## Layout

### Shell breakpoints

| Window width | Navigation | Notes |
| --- | --- | --- |
| `< 720` (compact) | Bottom bar (Flash, Devices, History, Settings) + top bar with brand, page title, theme toggle | No sidebar; page titles/headers collapse into the top bar; padding 16–20 px; dialogs become near-full-width sheets |
| `720–1059` (medium) | 64–72 px icon rail with tooltips, brand mark, bottom theme toggle | Page headers shown in content; Flash workspace usually single column |
| `≥ 1060` (expanded) | 216–232 px sidebar with labelled navigation, brand, theme toggle, version | Content area centered with a sensible maximum width (~1400 px) |

### Flash page

- **Compact/medium:** Target card, Firmware card, Options card, then the
  Session/action card, all in one scrollable column. The primary button stays
  visible within the session card rather than floating over content.
- **Expanded with content width ≥ 860 px:** two columns. Left (flexible):
  Target, Firmware, Options. Right (fixed ~340–360 px): Session card with
  summary, primary action, progress, result, and collapsible log. The right
  column may stick near the top while the left scrolls, but only if it does not
  clip at short window heights.
- **Target card:** selectable rows for each detected target (transport icon,
  name, detail, selected indicator). Rescan button in the card header. Below
  the list, protocol/connection fields appear for the selected target:
  - Serial: Protocol (STM32 UART bootloader / AVR STK500) and Baud rate.
  - UF2: short helper text; no settings.
  - OpenOCD: Adapter config, Target config, Transport (SWD/JTAG); tool path
    shown as helper text.
  - Simulator: short helper text.
- **Firmware card:** empty drop zone with Browse; loaded state with filename,
  format/size/address range/SHA-256/CRC-32, segment rows (scrollable if many),
  Replace/Remove actions, inline load error, and a "Load address" input only
  for raw binaries. Drag-and-drop anywhere over the page shows a clear drop
  target overlay.
- **Options card:** three toggle rows (erase, verify, reset) with one-line
  explanations; unsupported options are disabled with a reason. Options are
  persisted as defaults.
- **Session card:**
  - Idle: concise plan summary (target, image, selected steps), primary
    `Flash firmware` button, shortcut hint, and validation hint when disabled.
  - Running: phase label + percentage, progress bar (indeterminate when
    needed), bytes, elapsed/ETA, speed, compact throughput sparkline, Cancel
    button, and log console (auto-scrolling; copy action).
  - Success: success icon + "Firmware flashed successfully", summary rows
    (target, bytes, duration, verification), `Flash again` primary action,
    `View history` secondary, log toggle.
  - Failed/cancelled: clear error headline and details, Retry action, log open
    by default, Copy log.
- Primary `Flash firmware` is disabled unless a target and compatible firmware
  are ready and no session is running.
- On compact widths, long titles and file names elide with middle/right
  ellipsis and remain available via tooltips where hover exists.

### Devices page

- Header: title, subtitle, Rescan action, scanning state.
- Target rows/cards with transport icon, name, detail, transport badge, USB
  IDs or board ID, and a `Use for flashing` action that selects the target and
  navigates to Flash. OpenOCD is shown only when an executable is found; a
  short note explains how to configure it when absent.
- Concise guidance section with connection checklists for serial bootloaders,
  UF2 volumes, and OpenOCD. No fake buttons or dead links.

### History page

- Header with count, Clear action (confirmation dialog), and list of sessions
  (success/failure/cancelled). Each row shows firmware name, target, localized
  timestamp, duration, size, and status badge. Selecting a row opens a detail
  dialog with SHA-256, format, options, error (if any), and copy SHA action.
- Empty state with a short explanation and a `Go to Flash` action.

### Settings page

- **Appearance:** theme mode segmented control (Auto/Light/Dark), accent
  swatches, density (Comfortable/Compact), text size (Normal/Large), Reduce
  motion toggle.
- **Language:** current language row opening a searchable language dialog;
  list 32 languages by native name with English name and code; selection
  applies immediately and persists.
- **Flashing defaults:** erase, verify, reset toggles, default baud rate.
- **External tools:** OpenOCD executable path (auto-detect placeholder),
  detected path/status, Rescan; only relevant on desktop platforms.
- **About:** app version, Qt version, target architecture, license, shortcuts
  button, reset settings action (confirmation).
- Rows are single-column; labels/descriptions left, controls right on medium+
  and stacked on compact.

### Dialogs

- Language picker: search field, virtualized list, native name + English name,
  selected check, Esc/close, focus trapping; applies live on selection.
- Shortcuts help: grouped keyboard shortcuts using platform modifier glyphs.
- Confirmations: Clear history, Reset settings.
- History detail: all metadata of a session.
- All dialogs use the theme surface, 1px border, subtle shadow, rounded
  corners, and modal scrim; close on Esc and scrim click; return focus to the
  invoking control.

## Icons

Use a self-contained `AppIcon.qml` component built on `QtQuick.Shapes` (or
equivalent vector drawing) with a 24×24 viewBox, 1.8 px stroke, round caps and
joins, and `currentColor`-style `color` binding. Icons are semantic: bolt,
chip/device, usb, history/clock, settings/sliders, sun, moon, monitor, folder,
refresh, play, check, alert, info, close, trash, copy, globe, keyboard, chevron,
upload, shield/verify, erase, restart, file, terminal, search, arrow-left,
external. No emoji, icon fonts, or remote assets.

## Motion and feedback

- Page changes: instant or 120 ms opacity–translate crossfade; no 3D flips.
- Buttons: 90 ms hover/press colour transitions; keyboard focus uses a visible
  2 px ring.
- Progress bar value changes animate smoothly; percentage text updates at the
  controller's throttled cadence.
- Toasts: short (2.5 s) bottom-centre confirmations for copy/settings actions;
  errors live inline in context, not only in toasts.
- Loading states use text + small spinner; never block the UI.

## Input and accessibility

- Shortcuts (displayed with platform modifier):
  - Open firmware: `Ctrl/Cmd+O`
  - Rescan targets: `Ctrl/Cmd+R`
  - Start flashing: `Ctrl/Cmd+Enter`
  - Cancel flashing: `Esc`
  - Pages: `Ctrl/Cmd+1..4` (Flash, Devices, History, Settings)
  - Preferences: `Ctrl/Cmd+,`
  - Shortcut help: `F1`
  - Close dialog: `Esc`
- Shortcuts must be ignored while typing in a text field where appropriate, and
  dialogs must trap focus and restore it when closed.
- Every custom interactive element exposes role, name, state, and keyboard
  activation; icon-only buttons have Accessible.name and tooltips.
- Focus order follows visual order. Focus rings are never removed.
- Text and controls reflow without horizontal scrolling at 320 px width,
  including at 15–16 px body text and in verbose languages (German, Russian).
- Hit targets are ≥ 44 px on touch; rows use `TapHandler`/`HoverHandler` or
  Controls rather than mouse-only `MouseArea` where possible. Stylus acts as a
  precise pointer; no pressure-specific behaviour is required.
- Drag-and-drop and native file dialogs complement—not replace—the keyboard
  Browse flow.

