# Flash backends

This document describes the wire protocols, expected target state, and safety
behaviour implemented by SWProgrammer's backends. All backends run on a worker
thread and return a structured `FlashResult`; none throws exceptions.

## Virtual target (`SimulatorBackend`)

- **Transport:** none.
- **Purpose:** end-to-end workflow testing, screenshots, demos, and automated
  tests without hardware.
- **Behaviour:** runs the same preparation, erase, write, verify, and reset
  phases as real targets. Progress, throughput, and ETA are calculated from
  elapsed time and `FlashOptions::simulatorSpeedKBps` (default 160 KB/s).
- **Image support:** every valid firmware image.
- **Capabilities:** erase, verify, reset.
- **Cancellation:** honoured during every phase; partial progress is discarded.
- **Limits:** none; data is never sent anywhere.

## STM32 UART bootloader (`Stm32SerialBackend`)

- **Target state:** STM32 MCU started in its system memory bootloader
  (STM32 AN3155). This usually means BOOT0 is high (or the BOOT button is held)
  and the USART pins are wired to a USB-UART adapter or an on-board bridge.
  Some boards expose USB DFU instead; that is a different protocol and is not
  handled by this backend.
- **Serial settings:** 8 data bits, even parity, 1 stop bit, no flow control;
  baud rate configured in the UI (default 115200). The ROM bootloader
  auto-detects baud from the initial 0x7F sync byte.
- **Commands implemented:** sync (0x7F), GET (0x00), GET ID (0x02), READ
  memory (0x11), WRITE memory (0x31), extended erase (0x44) with fallback to
  standard erase (0x43), and GO (0x21). Every byte and every address/data
  block carries the AN3155 XOR checksum.
- **Sequence:**
  1. Open port, discard stale input, synchronize with retries.
  2. Read bootloader version and product ID; log them.
  3. If erase is enabled, issue global mass erase and wait for completion.
  4. Write each segment in 256-byte chunks, aligned to the segment address.
  5. If verify is enabled, read each written range back in 256-byte chunks and
     compare.
  6. If reset is enabled, execute GO at the image entry point (ELF/HEX entry
     when present) or the first segment address.
  7. Close the port.
- **Capabilities:** erase, verify, reset. Raw binaries use the load address from
  the UI; HEX/SREC/ELF addresses are used directly.
- **Safety:** address addition is overflow-checked; ACK/NACK mismatches abort
  immediately with the failing command named. Cancellation is checked between
  chunks and while waiting for long erase operations.
- **Limits:** write and read chunk size 256 bytes; no option-byte programming,
  no RDP handling, no automatic DTR/RTS boot entry (the user places the target
  in bootloader mode). Parts with a 128-byte maximum write size are not
  supported by this implementation; current STM32 families documented by ST
  accept 256-byte writes.

## AVR STK500v1 bootloader (`Stk500Backend`)

- **Target state:** AVR running an optiboot-compatible STK500v1 bootloader,
  such as an Arduino Uno, Nano, Mega, or Leonardo with its normal bootloader.
  Boards with a USB-serial bridge are reset into the bootloader by pulsing
  DTR/RTS when the port is opened. Bare UART wiring requires a manual reset.
- **Serial settings:** 8N1, configured baud rate (default 115200, matching
  current Arduino optiboot builds).
- **Commands implemented:** GET_SYNC (0x30/0x20), ENTER_PROGMODE (0x50),
  LEAVE_PROGMODE (0x51), CHIP_ERASE (0x52), LOAD_ADDRESS (0x55),
  PROG_PAGE (0x64), READ_PAGE (0x74), READ_SIGN (0x75). The command stream uses
  the STK500 `INSYNC` (0x14) / `OK` (0x10) framing and `0x20` end-of-packet
  marker.
- **Sequence:**
  1. Open port, pulse DTR/RTS, wait for the bootloader to start, drain input,
     and retry synchronization for a bounded window.
  2. Enter programming mode and read the three signature bytes. Common AVR
     signatures are mapped to flash size and page size; unknown signatures use
     a conservative 128-byte page size.
  3. Reject images outside the detected flash range or with unaligned
     addresses that cannot be expressed as pages.
  4. If erase is enabled, send chip erase and wait for completion.
  5. Program pages in 128/256-byte units using word addresses (classic AVR
     STK500v1 convention). Sparse images are padded with 0xFF to page
     boundaries; only pages covered by the image are written.
  6. If verify is enabled, read each page back and compare against the padded
     image bytes.
  7. Leave programming mode so the bootloader jumps to the application.
- **Capabilities:** erase, verify, reset (reset is implemented by leaving
  programming mode).
- **Safety:** each page write is bounded to the detected flash size; ACK/NACK
  and timeout errors include the command name. Cancellation is checked between
  pages.
- **Limits:** STK500v1/optiboot only; STK500v2, debugWIRE, ISP programmers on
  SPI, EEPROM/fuse/lock programming, and bootloader auto-baud negotiation are
  out of scope. The implementation targets classic AVRs with word-addressed
  flash; XMEGA and UPDI parts are not supported.

## UF2 bootloader (`Uf2Backend`)

- **Target state:** a UF2-capable device in bootloader mode exposing a mounted
  volume containing `INFO_UF2.TXT` (for example RP2040/RP2350 boards in
  BOOTSEL mode, nRF52/SAMD/ESP32-S2/S3 UF2 bootloaders).
- **Transport:** file copy into the mounted bootloader volume.
- **Image support:** UF2 containers only. `FirmwareLoader` validates every
  512-byte block (magic numbers, payload size, block numbering) and extracts
  main-flash segments for inspection.
- **Sequence:** verify the image and volume; write the original UF2 bytes to a
  collision-free `.uf2` filename in bounded 64 KiB chunks with `flush`/`fsync`;
  wait for the bootloader to consume the file (volume may disappear), and
  report completion. The bootloader validates blocks and reboots itself; the
  backend therefore does not expose erase/verify/reset options.
- **Capabilities:** write only; erase, verify, and reset are disabled in the UI
  with an explanation. A reset of the target happens automatically inside the
  bootloader.
- **Safety:** refuses to write outside the selected volume root, sanitizes file
  names, avoids overwriting an existing file, and handles the volume vanishing
  mid-copy as a special completion/failure case with a clear message.
- **Limits:** no filesystem implementation; relies on the host OS mounting the
  bootloader volume (Android/iOS/Web generally cannot mount USB mass storage
  from an app, so UF2 targets are listed only where the OS exposes volumes).

## OpenOCD (`OpenOcdBackend`)

- **Target state:** any target supported by OpenOCD through a debug probe
  (SWD/JTAG): ARM Cortex-M/A/R, RISC-V, MIPS, and others.
- **Transport:** external `openocd` process. The executable is auto-detected on
  `PATH` or configured in Settings -> External tools.
- **Command shape:**
  `openocd -f <adapter.cfg> -f <target.cfg> -c "transport select <swd|jtag>; program <image> [verify] [reset] exit"`.
  For raw binaries, `program` receives `0x<address>`; HEX/SREC/ELF/UF2 files
  are passed directly (OpenOCD handles ELF/HEX/SREC; UF2 is rejected).
- **Progress:** parsed from OpenOCD output where possible; otherwise reported
  as indeterminate while the process runs. All OpenOCD output is mirrored to
  the log panel for troubleshooting.
- **Capabilities:** verify and reset (mapped to `verify` and `reset` arguments
  of OpenOCD's `program` command); erase is managed by OpenOCD and not exposed
  as a separate toggle.
- **Safety:** arguments are passed as a list (never through a shell), adapter
  and target strings are validated against a conservative character set,
  cancellation terminates the child process, and a timeout prevents an
  indefinitely hung probe from blocking shutdown.
- **Limits:** relies on the user's OpenOCD installation and target configs;
  mobile/Web builds cannot spawn OpenOCD. The backend does not probe or
  enumerate actual debug probes; the OpenOCD entry is a configured adapter
  target. Advanced OpenOCD commands can be supplied through the adapter/target
  config names only.

## Image formats

| Format | Extensions | Address source | Entry point | Notes |
| --- | --- | --- | --- | --- |
| Raw binary | `.bin` | UI load address | First segment | Default base 0x08000000; change for AVR/other memory maps |
| Intel HEX | `.hex`, `.ihex`, `.ihx` | Record types 02/04 | Type 03/05 | Validates record checksums, EOF, and overlap |
| Motorola S-record | `.srec`, `.s19`, `.s28`, `.s37` | S1/S2/S3 records | S7/S8/S9 | Validates checksums and record counts |
| UF2 | `.uf2` | Block target addresses | None | Validates magic, payload size, block sequence; keeps original bytes |
| ELF | `.elf`, `.axf`, `.out` | `PT_LOAD` program headers | `e_entry` | 32/64-bit, little/big endian; rejects non-executable object files |

Common validation rules:

- Maximum input size defaults to 256 MiB.
- Addresses use 64-bit arithmetic with overflow checks.
- Segments are sorted, contiguous runs merged, and overlapping records rejected
  with a line-numbered error.
- Empty or truncated inputs are rejected with actionable messages.

