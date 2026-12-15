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
  1. Open port, discard stale input, and synchronize with up to five sync
     attempts. A NACK to the sync byte is accepted as "already synchronized"
     (the ROM ACKs the first sync after reset and NACKs later ones).
  2. Read bootloader version and product ID; log them, and check that the
     commands required by the selected options (WRITE, erase, READ, GO) are
     advertised.
  3. If erase is enabled, issue extended global mass erase (`0x44`, `0xFFFF`,
     checksum `0x00`) and wait for completion; if the target rejects it, fall
     back to standard erase (`0x43`, `0xFF 0x00`). Erase waits are polled so
     cancellation stays responsive.
  4. Write each segment in aligned spans of at most 256 bytes. AN3155 requires
     a 4-byte-aligned address and a length that makes `N+1` a multiple of 4,
     so partial leading/trailing words are padded with `0xFF`; adjacent
     segments whose padded spans touch are merged. The write frame carries
     `N-1`, the data, and the XOR checksum of the length byte and data.
  5. If verify is enabled, read each written aligned span back in chunks of at
     most 256 bytes (length byte plus complement) and compare only the image
     bytes, reporting address, expected, and actual on mismatch.
  6. If reset is enabled, execute GO at the image entry point (ELF/HEX entry
     when present) or the first segment address.
  7. Close the port.
- **Capabilities:** erase, verify, reset. Raw binaries use the load address from
  the UI; HEX/SREC/ELF addresses are used directly.
- **Safety:** address addition is overflow-checked; ACK/NACK mismatches abort
  immediately with the failing command named; cancellation is checked between
  chunks and while waiting for long erase operations. The transport is always
  closed on every path. Sync failure errors include BOOT0, wiring, baud-rate,
  and port-permission hints.
- **Limits:** write and read chunk size 256 bytes; no option-byte programming,
  no RDP handling, no automatic DTR/RTS boot entry (the user places the target
  in bootloader mode). Parts with a 128-byte maximum write size are not
  supported by this implementation; current STM32 families documented by ST
  accept 256-byte writes. Only global mass erase is implemented (no page
  erase); if a part rejects mass erase while Erase is enabled, disable Erase
  and use a target-specific workflow. A board that only exposes USB DFU
  (`0483:df11`) or SWD cannot use this backend.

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
  1. Open port at 8N1, pulse DTR/RTS (`true,false` for 40 ms, release, wait
     ~220 ms) to reset USB-serial boards into their bootloader, drain input,
     and retry GET_SYNC for a bounded ~3.4 s window (re-pulsing DTR/RTS once).
  2. Enter programming mode and read the three signature bytes. Twenty-seven
     common classic AVR signatures are mapped to flash size and page size
     (ATmega8 through ATmega2560/2561, including 328P/328PB and 32U4); unknown
     signatures log a warning and use 128-byte pages with a 256 KiB address
     limit.
  3. Reject images outside the detected flash range or with unaligned
     addresses that cannot be expressed as pages.
  4. If erase is enabled, send CHIP_ERASE and wait for completion. Rejection
     happens after signature detection and **before** erase so an oversized
     image cannot erase a smaller part.
  5. Program pages in 128/256-byte units using word addresses (classic AVR
     STK500v1 convention). Sparse images are padded with 0xFF to page
     boundaries; only pages covered by the image are written.
     ATmega2560/2561 images that cross 64 KiB boundaries use optiboot's
     `STK_UNIVERSAL` frame (`0x56 0x4D 0x00 <ext> 0x00 0x20`) to load the
     extended word-address byte, matching avrdude's `stk500_loadaddr()`
     behaviour, and invalidate the cached byte at 64 KiB-word boundaries.
  6. If verify is enabled, read each page back and compare against the padded
     image bytes.
  7. Leave programming mode so the bootloader jumps to the application.
     A missing reply to LEAVE_PROGMODE is logged as a warning but does not
     turn a completed write into a failure.
- **Capabilities:** erase, verify, reset (reset is implemented by leaving
  programming mode).
- **Safety:** each page write is bounded to the detected flash size; ACK/NACK
  and timeout errors include the command name. Cancellation is checked between
  pages and during sync/erase waits. NOSYNC responses trigger resynchronization
  and a bounded retry; the transport is always closed.
- **Limits:** STK500v1/optiboot only; STK500v2, debugWIRE, ISP programmers on
  SPI, EEPROM/fuse/lock programming, and bootloader auto-baud negotiation are
  out of scope. Images are limited to 256 KiB; XMEGA and UPDI parts are not
  supported. Native-USB AVR boards (for example Leonardo) do not use a
  USB-serial DTR auto-reset; they need a 1200-bps touch or a manual reset
  before flashing.

## UF2 bootloader (`Uf2Backend`)

- **Target state:** a UF2-capable device in bootloader mode exposing a mounted
  volume containing `INFO_UF2.TXT` (for example RP2040/RP2350 boards in
  BOOTSEL mode, nRF52/SAMD/ESP32-S2/S3 UF2 bootloaders).
- **Transport:** file copy into the mounted bootloader volume.
- **Image support:** UF2 containers only. `FirmwareLoader` validates every
  512-byte block (magic numbers, payload size, block numbering) and extracts
  main-flash segments for inspection.
- **Sequence:** verify the image and volume; write the original UF2 bytes to a
  sanitized, collision-free `.uf2` filename in bounded 64 KiB chunks with
  `flush`/`fsync` (existing names get `_1`–`_99` suffixes); wait briefly for
  the bootloader to consume the file, treating a disappeared volume as success
  once all bytes are written; report completion. Partial files are removed on
  write failure or mid-copy cancellation. The bootloader validates blocks and
  reboots itself; the backend therefore does not expose erase/verify/reset
  options.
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
  `openocd -f <adapter.cfg> -c "transport select <transport>" -f <target.cfg> -c "program <image> [address] [verify] [reset] exit"`.
  The transport selection is placed **before** the target config because
  target configs commonly auto-select a transport while loading; changing it
  afterwards fails with "Can't change session's transport after the initial
  selection was made" (verified with OpenOCD 0.12). For raw binaries,
  `program` receives `0x<address>`; ELF/HEX/SREC are passed directly (UF2 is
  rejected).
- **Adapter transport mapping:** the UI offers SWD and JTAG. For ST-LINK HLA
  configs (`interface/stlink.cfg`, `stlink-v1.cfg`, `stlink-v2.cfg`,
  `stlink-v2-1.cfg`) these map to `hla_swd`/`hla_jtag`; for
  `interface/stlink-dap.cfg` they map to `dapdirect_swd`/`dapdirect_jtag`.
  Other adapters (CMSIS-DAP, J-Link, FTDI, …) receive `swd`/`jtag` unchanged.
- **Progress:** parsed from OpenOCD output where possible; otherwise reported
  as indeterminate while the process runs. All OpenOCD output is mirrored to
  the log panel for troubleshooting.
- **Capabilities:** verify and reset (mapped to `verify` and `reset` arguments
  of OpenOCD's `program` command); erase is managed by OpenOCD and not exposed
  as a separate toggle.
- **Safety:** arguments are passed as a list (never through a shell), adapter,
  target, transport, and firmware paths are validated before execution,
  cancellation terminates the child process, and a timeout prevents an
  indefinitely hung probe from blocking shutdown. Failure output prefers
  explicit `Error:`/`** ... Failed **` lines over incidental stderr/stdout
  ordering.
- **Limits:** relies on the user's OpenOCD installation and target configs;
  builds without `QProcess` (iOS, WebAssembly) report a clear unavailable
  error, and mobile/Web cannot launch OpenOCD. The backend does not probe or
  enumerate actual debug probes; the OpenOCD entry is a configured adapter
  target. Custom HLA adapter configs with names other than the five ST-LINK
  configs above would need a transport escape hatch in a future release.

## Image formats

| Format | Extensions | Address source | Entry point | Notes |
| --- | --- | --- | --- | --- |
| Raw binary | `.bin` | UI load address | None (reset uses first segment) | Default base 0x08000000; change for AVR/other memory maps |
| Intel HEX | `.hex`, `.ihex`, `.ihx` | Record types 02/04 | Type 03/05 | Validates record checksums, EOF, and overlap |
| Motorola S-record | `.srec`, `.s19`, `.s28`, `.s37` | S1/S2/S3 records | S7/S8/S9 | Termination record required; validates checksums and counts |
| UF2 | `.uf2` | Block target addresses | None | Validates magic, payload size, block sequence/count; keeps original bytes |
| ELF | `.elf`, `.axf`, `.out` | `PT_LOAD` program headers | `e_entry` | 32/64-bit LE/BE; ET_EXEC/ET_DYN; validates headers and sections |

Common validation rules:

- Maximum input size defaults to 256 MiB.
- Addresses use 64-bit arithmetic with overflow checks.
- Segments are sorted, contiguous runs merged, and overlapping records rejected
  with a line-numbered error.
- Empty or truncated inputs are rejected with actionable messages.
- Entry points: Intel HEX type 03/05 and S-record S7/S8/S9 set an entry point
  whenever present (even address zero); ELF sets it when `e_entry` is nonzero;
  raw binaries and UF2 carry no entry point.
- Intel HEX requires an EOF record and rejects non-blank content after it;
  S-record requires a termination record (S7/S8/S9). S0 and S5/S6 count records
  are optional and validated when present.
- ELF loader segments prefer `p_paddr` for executables and `p_vaddr` for ET_DYN;
  BSS-only segments are skipped; section headers/ranges are validated when
  present. Non-executable object files are rejected.
