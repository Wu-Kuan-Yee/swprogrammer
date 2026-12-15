# User guide

SWProgrammer writes compiled firmware images to microcontrollers, UF2
bootloader volumes, and OpenOCD-compatible debug targets. This guide walks
through the interface and the target-specific setup for each supported path.

## Before you start

- Have the firmware image your build produced: raw `.bin`, Intel `.hex`,
  Motorola `.srec`, `.elf`, or `.uf2`.
- Connect the target and put it into the mode required by the selected backend
  (system bootloader, optiboot, UF2 bootloader, or debug probe).
- Close other applications that may hold the serial port or mount the UF2
  volume.
- No network connection is required. SWProgrammer does not collect telemetry,
  contact update servers, or send firmware anywhere except the target you
  select.

On first launch, SWProgrammer chooses a UI language from the system locale
(falling back to English) and follows the system light/dark appearance. Both
can be changed at any time in Settings.

## The Flash page

![Flash page in light mode](screenshots/flash-light.png)

The Flash page is the main workspace. It is arranged as three setup cards
(Target, Firmware, Options) and a Session card that shows the plan, progress,
and result. On wide windows these appear in two columns; on compact windows
they stack in one scrollable column.

### 1. Choose a target

SWProgrammer scans for targets in the background and lists them in the Target
card:

- **Serial port** – a UART bridge or board port. Use the Protocol selector to
  choose **STM32 UART bootloader** or **AVR STK500 bootloader**, then pick the
  baud rate. Select the port that belongs to the target, not another Bluetooth
  or debug port.
- **UF2 bootloader** – a mounted USB mass-storage volume containing
  `INFO_UF2.TXT`. The card shows the board/model reported by the bootloader.
- **OpenOCD debug probe** – available when OpenOCD is installed and detected.
  Set the adapter config, target config, and transport (SWD or JTAG) under the
  target list. The resolved executable is shown below the fields; choose a
  custom executable in Settings → External tools if needed.
- **Virtual target** – a deterministic simulator that runs the entire erase,
  write, verify, and reset workflow without hardware. Use it to explore the
  interface or practise a workflow before connecting a board.

Use the rescan button in the card header after connecting or resetting a
device. The selected target is kept across scans as long as it remains
available.

Click **Use for flashing** on the Devices page to select a target there and
jump back to Flash.

### 2. Load firmware

Choose **Browse** or drag a file onto the page. Supported formats:

| Format | Extensions | Address information |
| --- | --- | --- |
| Raw binary | `.bin` | You supply the load address; default `0x08000000` |
| Intel HEX | `.hex`, `.ihex`, `.ihx` | Extended linear/segment records and start address |
| Motorola S-record | `.srec`, `.s19`, `.s28`, `.s37` | S1/S2/S3 records and S7/S8/S9 entry |
| UF2 | `.uf2` | Per-block target addresses |
| ELF | `.elf`, `.axf`, `.out` | `PT_LOAD` segments and entry point |

After loading, the card shows the file name, format, payload size, address
segments, SHA-256, CRC-32, and entry point (when known). Hovering over the file
name reveals its full path. The loader validates checksums, record structure,
truncation, overlaps, and address overflow; malformed files are rejected with
an inline explanation and nothing is written.

For raw binaries only, a **Load address** field lets you set the base address
used by the segments. The address is hexadecimal and accepts an optional `0x`
prefix. When the protocol is STM32 or OpenOCD, the default is `0x08000000`;
selecting AVR STK500 switches the automatic default to `0x00000000` unless you
have entered a custom address. The field is hidden for formats that carry
their own addresses.

### 3. Review options

Three options can be toggled per session and are saved as defaults:

- **Erase before writing** – chip/mass erase before programming. Disable it
  when your bootloader or workflow manages erase itself.
- **Verify after writing** – read the written range back and compare.
- **Reset after flashing** – start the application or leave programming mode
  so the target runs.

Unsupported options are disabled with a note:

- UF2 bootloaders validate and reboot by themselves, so erase, verify, and
  reset are not offered.
- OpenOCD manages erase internally and does not expose a separate erase
  toggle; verify and reset map to OpenOCD's `program` arguments.

### 4. Flash

The Session card summarises the target, image, and selected steps. When
everything is valid, **Flash firmware** becomes available; the shortcut is
shown on the button (Ctrl/Cmd+Enter).

While flashing, the card shows:

- the current phase (preparing, erasing, writing, verifying, resetting),
- overall percentage and progress bar (or an indeterminate bar for OpenOCD
  when it does not report percentages),
- bytes transferred, throughput, ETA, and a small throughput sparkline,
- a collapsible log console with timestamps and severity colours,
- a **Cancel** button. Cancellation is cooperative and checked between chunks;
  the transport or OpenOCD process is always released.

When the session ends, the card shows one of:

- **Success** – bytes written, duration, verification result, and actions to
  flash again or view history.
- **Failed** – a localized error message, the log expanded by default, a retry
  action, and a copy-log action.
- **Cancelled** – a neutral result with retry and copy-log actions.

Every completed, failed, or cancelled session is saved to History. Changing
the target, firmware, or options after a finished session returns the card to
the idle state so it is always clear what the next action will do.

## Devices page

The Devices page lists all detected targets with transport, port/volume
metadata, and USB IDs where available. Each row has **Use for flashing**,
which selects the target and returns to Flash. The page also includes short
connection checklists for serial bootloaders, UF2 volumes, and OpenOCD, and
explains how to make the OpenOCD entry appear when it is not installed.

## History page

![History page](screenshots/history-light.png)

History stores up to 200 sessions in `history.json` in the platform
application-data directory. Entries record the firmware name, target, backend,
format, size, SHA-256, duration, options, status (success, failed, cancelled),
and failure message. Select an entry to open its details; **Clear history**
asks for confirmation.

History never stores firmware contents. The full path of the loaded firmware is
not shown in the list; the file name and digest are kept so a session can be
identified.

## Settings

![Settings page in dark mode](screenshots/settings-dark.png)

### Appearance

- **Theme**: Auto (follows the system colour scheme), Light, or Dark. Manual
  choices also update Qt's colour scheme so native dialogs and window chrome
  match where the platform supports it.
- **Accent**: Blue, Teal, Indigo, or Amber. Each accent has tuned light and dark
  variants with accessible contrast for primary buttons.
- **Density**: Comfortable or Compact changes control heights, card padding,
  and row heights.
- **Text size**: Normal or Large scales type tokens across the interface.
- **Reduce motion**: Disables transitions and sets motion durations to zero.
  You can also enable this through the platform's accessibility preferences
  where Qt reports them.

### Language

Choose from 32 interface languages in a searchable picker. Selection applies
immediately and is persisted. Dates, numbers, and durations follow the chosen
locale. See [i18n.md](i18n.md) for the list and translation workflow.

### Flashing defaults

Erase, verify, reset, and baud rate defaults are shared with the Flash page;
changing them in either place persists the choice.

### External tools

Set an explicit OpenOCD executable path or leave the field empty to
auto-detect `openocd` on `PATH`. The resolved path and availability are shown
next to the field. Changing the path triggers a target rescan so the OpenOCD
probe appears or disappears accordingly. This section is most useful on
desktop platforms; mobile and browser builds cannot launch external tools.

### About

Shows the application version, Qt version, target architecture, platform, and
license, plus shortcuts help and **Reset settings**. Reset restores appearance,
language, flashing defaults, and tool paths; it does not delete history or the
currently loaded firmware.

## Keyboard, pointer, touch, and pen

SWProgrammer supports mouse, trackpad, touch, and pen input through Qt's
pointer handling. Touch targets are at least 44 px; rows and custom controls
respond to tap, click, Enter, and Space; visible focus rings appear for
keyboard navigation. Hover tooltips are supplementary and never the only way
to reach an action.

### Shortcuts

On macOS, `Ctrl` in the table means the Command key (⌘). The Shortcuts dialog
(F1) displays the exact glyphs for your platform.

| Action | Shortcut |
| --- | --- |
| Open firmware | Ctrl/Cmd + O |
| Rescan targets | Ctrl/Cmd + R |
| Start flashing | Ctrl/Cmd + Enter |
| Cancel flashing | Esc |
| Go to Flash / Devices / History / Settings | Ctrl/Cmd + 1 / 2 / 3 / 4 |
| Open Settings | Ctrl/Cmd + , |
| Shortcut help | F1 |
| Close dialog | Esc |

Shortcuts are disabled while a modal dialog is open where they would conflict.

## Target setup guides

### STM32 UART bootloader

SWProgrammer implements the STM32 system-memory UART bootloader protocol
(ST AN3155): sync, version/PID query, mass erase, 256-byte memory writes,
read-back verification, and GO.

1. Connect the STM32's USART pins to a USB-UART adapter (3.3 V logic) or use an
   on-board bridge. TX/RX must cross over; ground must be common.
2. Enter system bootloader mode: set BOOT0 high (or hold the board's BOOT
   button) and reset the MCU. Some boards use a jumper or a dedicated button.
3. Select the serial port and **STM32 UART bootloader**, choose 115200 baud
   (the ROM bootloader auto-detects baud from the sync byte; higher rates may
   work depending on the part and adapter), and load a `.bin`/`.hex`/`.srec`/
   `.elf` image whose addresses match the STM32 flash mapping (typically
   `0x08000000`).
4. Flash, then return BOOT0 low and reset to run the new application.

Notes:

- This backend does not implement USB DFU (`0483:df11`) or SWD/JTAG flashing;
  use a DFU-capable tool or OpenOCD for those.
- The backend performs a global mass erase when Erase is enabled. It does not
  program option bytes, read/write protection, or OTP areas. If a specific
  part rejects global mass erase, disable Erase and follow its page-erase
  workflow.
- Writes are issued in at most 256-byte, 4-byte-aligned chunks; any partial
  leading/trailing word is padded with `0xFF`. Verification reads aligned
  spans back and compares only the image bytes. If the sync fails, check BOOT0,
  wiring, port permissions, and that no other application holds the port.
- Reset after flashing issues GO at the image entry point (ELF/HEX/SREC entry
  when present, otherwise the first segment address).

### AVR STK500v1 bootloader

This backend targets classic AVRs running an optiboot-compatible STK500v1
bootloader, such as Arduino Uno, Nano, Mega, and Leonardo boards using their
normal serial bootloader.

1. Connect the board over USB; on boards with a USB-serial bridge the backend
   pulses DTR/RTS to reset the MCU into the bootloader. For a bare UART, press
   reset manually when prompted or retry.
2. Select the serial port, **AVR STK500 bootloader**, and the baud rate
   matching the installed bootloader (115200 for current optiboot builds;
   older boards may use 57600 or 19200).
3. Load a `.hex`/`.bin` image and flash.

Notes:

- The backend reads the device signature, maps common AVRs to their flash size
  and page size (27 common classic parts), programs pages with 0xFF padding,
  and verifies by reading pages back. ATmega2560/2561 images up to 256 KiB are
  supported, including extended addressing across 64 KiB boundaries; unknown
  signatures use 128-byte pages and a 256 KiB limit.
- STK500v2, USBasp/SPI programmers, XMEGA, and UPDI parts are not supported.
- Very large images may exceed the supported flash range for the detected
  part; the backend reports a clear error before writing if the image does not
  fit.
- Native-USB AVR boards (for example Leonardo) do not use a USB-serial DTR
  auto-reset; trigger the bootloader manually (or with a 1200-bps touch) and
  retry.

### UF2 bootloader

UF2 bootloaders expose a small read-only-looking USB drive; copying a `.uf2`
file to it programs the target.

1. Put the board into UF2 bootloader mode (for RP2040 boards, hold BOOTSEL
   while connecting USB; for other boards use their documented method).
2. Wait for the volume to mount (for example `RPI-RP2`), then press Rescan in
   SWProgrammer. The volume appears if it contains `INFO_UF2.TXT`.
3. Load a `.uf2` image, select the volume, and flash. The backend writes the
   file in 64 KiB chunks with flushing; the bootloader validates each 512-byte
   block and reboots automatically when the copy is complete.
4. The volume may disappear while SWProgrammer is completing the copy; that is
   normal.

Notes:

- Only `.uf2` images are accepted by UF2 targets.
- Erase, verify, and reset options are hidden because the bootloader owns
  those steps.
- File names are sanitized and collisions get `_1`–`_99` suffixes; a partial
  file is removed if the write fails or is cancelled before completion.
- Android, iOS/iPadOS, HarmonyOS, and web browsers generally do not expose
  arbitrary USB mass-storage volumes to applications; UF2 targets therefore
  appear only on desktop systems where the OS mounts the volume.

### OpenOCD debug probe

OpenOCD drives SWD/JTAG probes for many architectures (ARM, RISC-V, MIPS, and
others).

1. Install OpenOCD and make sure `openocd` is on `PATH`, or set its full path
   in Settings → External tools.
2. Press Rescan. An **OpenOCD debug probe** target appears.
3. Enter the adapter config (for example `interface/cmsis-dap.cfg`,
   `interface/stlink.cfg`, `interface/jlink.cfg`) and target config (for
   example `target/stm32f4x.cfg`, `target/esp32s3.cfg`), and choose `swd` or
   `jtag`. ST-LINK adapter configs are mapped automatically to OpenOCD's HLA
   or dapdirect transports (`hla_swd`/`hla_jtag`, `dapdirect_swd`/
   `dapdirect_jtag`); leave the selection on SWD or JTAG as appropriate.
4. Load a raw `.bin` (set the load address), `.elf`, `.hex`, or `.srec` file and
   flash. Raw binaries require a path to a real file; the command passed to
   OpenOCD is shown in the log.

OpenOCD output is mirrored in the log console. Progress is parsed from
OpenOCD where available and otherwise shown as indeterminate. Cancelling
terminates the child process. SWProgrammer validates config strings and passes
arguments directly without a shell. The transport selection is passed before
the target config so target configs that auto-select a transport work
correctly. If the target is not detected, verify the probe with OpenOCD on the
command line first.

### Virtual target

Select **Virtual target** to exercise the full workflow without hardware. It
accepts every valid image, reports realistic phases, speed, ETA, and logs, and
never opens a device. Throughput is simulated (about 160 KB/s by default), so a
256 KiB image takes a few seconds. This is also the target used for automated
tests and documentation screenshots.

## Troubleshooting

**The serial port is missing or permission is denied.**

- Linux/BSD: grant your user access to the serial device group, typically
  `dialout` (Debian/Ubuntu) or `uucp` (Arch, some BSDs), then sign out and back
  in: `sudo usermod -aG dialout "$USER"`. On Solaris/illumos, check `/dev/term`
  and device permissions.
- macOS: install the bridge driver if your USB-UART adapter needs one; some
  clones need vendor drivers. The port appears under `/dev/cu.*`.
- Windows: install the adapter's driver; the port appears as `COMx` in Device
  Manager.
- Ensure no serial monitor or terminal holds the port exclusively.

**STM32 sync fails.**

Check BOOT0/BOOT button state, TX/RX crossing, 3.3 V logic levels, common
ground, and that the baud rate matches. Some boards require holding reset and
boot buttons in a specific order. Confirm with a known-good UART terminal that
the bootloader responds to `0x7F` (ACK `0x79`). USB DFU-only boards cannot use
this UART backend.

**AVR target does not enter programming mode.**

Verify the board actually runs an optiboot/STK500v1 bootloader and that the
baud rate matches. Boards without DTR auto-reset need a manual reset just
before the sync window. USBasp/SPI programmers are a different protocol.

**A UF2 volume is not listed.**

Confirm the board is in UF2 bootloader mode, the volume is mounted by the OS,
and `INFO_UF2.TXT` is present at its root. On Linux, check the mount point under
`/media` or `/run/media`; on Windows, the drive letter; on macOS, `/Volumes`.
Mobile and browser builds usually cannot see these volumes.

**OpenOCD is not detected.**

Install OpenOCD, ensure `openocd --version` works in a terminal, or set the
absolute path in Settings → External tools, then rescan. Check that the adapter
and target config names exist in your OpenOCD installation.

**Firmware is rejected during loading.**

Read the inline error: it points to the offending record/line, checksum,
address overflow, overlap, unsupported ELF type, or malformed UF2 block. Raw
binaries are accepted as a single segment; if an image is meant for a specific
flash address, set the load address accordingly.

**Flashing fails verification.**

Check power supply stability, target voltage, clock/baud tolerance, and cable
quality. For STM32, lower the baud rate; for AVR, verify the bootloader's baud.
For OpenOCD, inspect the full OpenOCD output in the log; verify the target
config matches the chip.

**Where are my settings and history stored?**

Settings use the platform's native QSettings store (registry on Windows, plist
or config files on macOS/Linux/BSD) under the SWProgrammer organization.
History is `history.json` in the platform application-data directory
(`QStandardPaths::AppDataLocation`). Deleting history in the app or removing
that file resets it. No data is sent off the machine.

## Command line

```sh
swprogrammer [firmware]
swprogrammer --version
swprogrammer --help
```

Passing a firmware path opens the app with that image loaded, ready for target
selection. It does not flash automatically.

## See also

- [Backend protocol notes](backends.md)
- [Platform support and transport matrix](platform-support.md)
- [Packaging and distribution](packaging.md)
- [Localization](i18n.md)
