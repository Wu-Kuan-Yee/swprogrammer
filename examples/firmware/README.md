# Example firmware images

These are **synthetic test images** created for SWProgrammer. They are not a
working blink program and they are not bootable firmware. They exist so that
the firmware parsers, the simulator backend, the UF2 workflow, and the STM32
UART and OpenOCD paths can be exercised without real hardware, and so that
every supported image format is represented by a file that is safe to commit
and share.

> **Warning: do not flash these files to real hardware expecting them to run.**
> A microcontroller programmed with one of these images will not blink an LED
> or start an application; the payload is deterministic synthetic data. The
> `.bin`, `.hex`, `.srec`, and `.elf` images write 256 KiB at `0x08000000`
> (STM32 flash); the `.uf2` writes 256 KiB at `0x10000000` (RP2040 flash).
> Using them on a board you have set aside to exercise a flashing workflow is
> harmless, but do not expect the image to do anything afterwards.

## Files

| File | Format | Base address | Entry | Payload | File size | Intended backend(s) |
| --- | --- | --- | --- | --- | --- | --- |
| `demo_blinky.bin` | Raw binary | `0x08000000` (UI load address) | none | 262,144 B (256 KiB) | 262,144 B (256 KiB) | Simulator; STM32 UART; OpenOCD |
| `demo_blinky.hex` | Intel HEX | `0x08000000` (embedded) | `0x08000000` (type 05) | 262,144 B (256 KiB) | 622,688 B (608.1 KiB) | Simulator; STM32 UART; OpenOCD |
| `demo_blinky.srec` | Motorola S-record | `0x08000000` (embedded) | `0x08000000` (S7) | 262,144 B (256 KiB) | 585,831 B (572.1 KiB) | Simulator; STM32 UART; OpenOCD |
| `demo_blinky.elf` | ELF32 ARM executable | `0x08000000` (PT_LOAD) | `0x08000101` (Thumb bit set) | 262,144 B (256 KiB) | 266,240 B (260 KiB) | Simulator; STM32 UART; OpenOCD |
| `demo_blinky.uf2` | UF2 (RP2040 family) | `0x10000000` (embedded) | none | 262,144 B (256 KiB) | 524,288 B (512 KiB) | UF2 bootloader volume (RP2040/RP2350 BOOTSEL) |

The `.bin`, `.hex`, `.srec`, and `.elf` files carry the same STM32-flavoured
256 KiB payload, so loading any of them produces the same memory image (the
ELF additionally reports its own entry point). The `.uf2` container carries a
separate RP2040-flavoured payload of the same size and layout, addressed at
`0x10000000`; the two payloads differ in their vector table, image base, and
LCG seed.

### Integrity

SHA-256 and CRC-32/ISO-HDLC values for the files themselves (CRC-32 is shown
as `0x%08X`, matching the application's display):

| File | Bytes | SHA-256 | CRC-32 |
| --- | ---: | --- | --- |
| `demo_blinky.bin` | 262,144 | `4b07409b18204effbaa6c19593a9745019097ce9c1860acc33f13b00d8f277f0` | `0x11026CE2` |
| `demo_blinky.hex` | 622,688 | `48d6b1189a7ad5c05340dd0c8a6821add8ba1bcd521fe5ef6b60092371d0faef` | `0xA02AE36C` |
| `demo_blinky.srec` | 585,831 | `1a4c159fcd97b20817146be882ff0ae7a5a5c7ca94e1612e7ce77c5ce6ae0cf4` | `0x4FB4160B` |
| `demo_blinky.elf` | 266,240 | `4095d95824ecc7b754dd4dea3a2f909b784671319f52c3e8dbec8bd9f85aba21` | `0x473EBB18` |
| `demo_blinky.uf2` | 524,288 | `ba7a9a9a38f91a2a271223d9ffe878b300e7d4120640e38d57ce231592eeceb5` | `0xA7979296` |

The extracted 256 KiB payloads are:

| Payload | Bytes | SHA-256 | CRC-32 |
| --- | ---: | --- | --- |
| STM32 payload (`.bin` / `.hex` / `.srec` / `.elf`) | 262,144 | `4b07409b18204effbaa6c19593a9745019097ce9c1860acc33f13b00d8f277f0` | `0x11026CE2` |
| RP2040 payload (`.uf2`) | 262,144 | `3a77c53699177eb59bd6901d8074a461d9091690bd91d60fadb0262c646b09ea` | `0x521FFF9C` |

For `.bin` the payload is the file itself; for the container formats the
payload is the data reconstructed from the records, blocks, or `PT_LOAD`
segment. `python3 scripts/generate-examples.py --check` re-derives every file
and verifies these hashes against the checked-in files and this README.

## Loading the images

### In SWProgrammer

1. Open the **Flash** page.
2. In the **Firmware** card, choose **Browse** (or drop a file onto the
   window) and pick one of the files above.
3. For `demo_blinky.bin`, leave the default **Load address** at `0x08000000`.
   The HEX, S-record, ELF, and UF2 files carry their own addresses, so the
   load-address field is not used for them.
4. Choose a target and flash:

- **Simulator** — select the virtual target and press **Flash firmware**.
  No hardware is required; the simulator runs the same erase, write, verify,
  and reset phases as a real target. This is the quickest way to exercise the
  full workflow and every file format except UF2-specific checks.
- **STM32 UART bootloader** — put the board in its system-memory bootloader
  (BOOT0 high or the BOOT button held) and select the serial target with
  protocol *STM32 UART bootloader*. Any of `demo_blinky.bin`, `.hex`, `.srec`,
  or `.elf` works; all four cover `0x08000000`–`0x0803FFFF`.
- **UF2 bootloader** — use `demo_blinky.uf2` only, with an RP2040/RP2350 board
  in BOOTSEL mode so its volume (containing `INFO_UF2.TXT`) is mounted. The
  backend copies the original UF2 file unchanged; the bootloader validates the
  blocks and reboots. Do not send the `0x08000000` images to the UF2 backend,
  and do not send `demo_blinky.uf2` to a serial or OpenOCD target.
- **OpenOCD** — select the OpenOCD target (requires an `openocd` executable
  configured in Settings → External tools). HEX, S-record, and ELF files are
  passed to OpenOCD directly; raw binaries receive the load address as
  `0x08000000`. For example, the equivalent OpenOCD invocations are:

  ```sh
  openocd -f interface/cmsis-dap.cfg -f target/stm32f1x.cfg \
    -c "program examples/firmware/demo_blinky.elf verify reset exit"
  openocd -f interface/cmsis-dap.cfg -f target/stm32f1x.cfg \
    -c "program examples/firmware/demo_blinky.bin 0x08000000 verify reset exit"
  ```

  Replace the adapter and target configs with those for your probe and MCU.
  SWProgrammer does not currently ship a command-line interface; the commands
  above show what the OpenOCD backend equivalent does and can be run directly
  with OpenOCD.

### What the loader reports

| File | Detected format | Segments | Entry point |
| --- | --- | --- | --- |
| `demo_blinky.bin` | Raw binary | 1 segment at `0x08000000`, 262,144 B | none (uses load address) |
| `demo_blinky.hex` | Intel HEX | 1 merged segment at `0x08000000`, 262,144 B | `0x08000000` |
| `demo_blinky.srec` | Motorola S-record | 1 merged segment at `0x08000000`, 262,144 B | `0x08000000` |
| `demo_blinky.elf` | ELF32 ARM executable | 1 `PT_LOAD` segment at `0x08000000`, 262,144 B | `0x08000101` |
| `demo_blinky.uf2` | UF2 | 1 merged main-flash segment at `0x10000000`, 262,144 B | none |

The ELF entry point has the ARM Thumb bit set (`0x08000101`, so execution
would start at `0x08000100` in Thumb state); the hex and S-record start
records carry the image base (`0x08000000`).

## What is inside the payload

Each 256 KiB payload is generated by the same deterministic layout:

| Offset | Contents |
| --- | --- |
| `0x00000`–`0x000FF` | 64-entry Cortex-M vector table (64 × little-endian `u32`): initial stack pointer, reset vector, 16 core exception vectors, 48 external interrupt vectors. Every implemented and non-reserved vector points at the shared Thumb entry `base + 0x101`; reserved or unused vectors are `0`. STM32: SP `0x20020000`, reset `0x08000101`. RP2040: SP `0x20042000`, reset `0x10000101`. |
| `0x00100`–`0x0015F` | 96-byte ASCII banner, NUL padded: `SWProgrammer synthetic demo image \| STM32 @ 0x08000000 \| NOT bootable` (the UF2 payload uses the RP2040 variant). The reset vector points here so entry-point handling can be tested; this is a label, not executable code. |
| End of every 4 KiB block | 32-byte trailer: `SWP-DEMO` magic (8 B), block index (`u32`, 0–63), block count (`u32`, 64), payload size (`u32`, 262144), image base (`u32`), block address (`u32`), `DMO1` tag (4 B). |
| All other bytes | Deterministic pseudo-random stream from a 32-bit LCG: `state = (state × 1664525 + 1013904223) mod 2³²`, each state emitted little-endian. Seeds: `0x53575031` (STM32), `0x53575032` (RP2040). |

Format-specific details:

- **Intel HEX** — type 04 extended linear address records select the 64 KiB
  windows `0x0800`–`0x0803`; each data record holds 32 bytes; a type 05 start
  linear address record carries `0x08000000`; the file ends with the EOF
  record `:00000001FF`. LF line endings.
- **Motorola S-record** — S0 header `SWP-DEMO STM32 demo_blinky 256KiB`,
  64-byte S3 data records at `0x08000000`–`0x0803FFFF`, an S5 record count of
  4096, and an S7 entry record for `0x08000000`. LF line endings.
- **ELF** — ELF32 little-endian, `ET_EXEC`, `EM_ARM` (40), `e_flags`
  `0x05000000` (EABI version 5), one `PT_LOAD` program header at file offset
  `0x1000` with `p_vaddr`/`p_paddr` `0x08000000`, `p_filesz`/`p_memsz`
  262,144, flags `R|X` (5), and `p_align` `0x1000`; `e_entry` `0x08000101`.
  There is no section header table; 4 KiB of zero padding separates the
  headers from the segment, giving a 266,240-byte file.
- **UF2** — 1024 blocks of 512 bytes: start magics `0x0A324655` and
  `0x9E5D5157`, flags `0x00002000` (family ID present), target address
  `0x10000000 + 256 × block`, payload size 256, block number 0–1023, total
  blocks 1024, family ID `0xE48BFF56` (RP2040), 256 bytes of payload, end
  magic `0x0AB16F30`; unused bytes are zero. The file is exactly 524,288
  bytes.

## Regenerating and verifying

The images are generated by a standard-library-only script with no
timestamps, host-specific data, or environment-dependent randomness:

```sh
python3 scripts/generate-examples.py           # regenerate and print hashes
python3 scripts/generate-examples.py --check   # verify files + README hashes
```

Re-running the generator is byte-identical. If the payload layout or record
sizes are changed, run the generator and update the hash tables above; the
`--check` mode fails until the README matches the files. The images are
committed as regular files (see `.gitattributes`); no build step is required
to use them.

## License

The example firmware images and `scripts/generate-examples.py` are original
work created for SWProgrammer and are released under the MIT License (see the
repository `LICENSE`). The payload is synthetic data; no third-party code or
copyrighted material is included. The images contain no timestamps, host
names, or other development-environment details.
