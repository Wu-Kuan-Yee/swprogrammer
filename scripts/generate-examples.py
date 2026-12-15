#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate the synthetic example firmware images under examples/firmware/.

The files are deterministic test data for exercising SWProgrammer's firmware
parsers, the simulator backend, UF2 images, and the UART/OpenOCD workflows.
They are NOT real firmware and will not blink an LED or boot a microcontroller;
do not flash them to real hardware expecting them to run.

Five formats are produced from one deterministic payload generator:

  demo_blinky.bin    raw 256 KiB binary at 0x08000000
  demo_blinky.hex    Intel HEX of the same payload at 0x08000000, entry 0x08000000
  demo_blinky.srec   Motorola S-record of the same payload, entry 0x08000000
  demo_blinky.elf    ELF32 ARM executable, one PT_LOAD at 0x08000000, entry 0x08000101
  demo_blinky.uf2    UF2 for RP2040 flash at 0x10000000 (1024 blocks, 256 KiB payload)

The STM32-flavoured payload (bin/hex/srec/elf) and the RP2040-flavoured
payload (uf2) share a layout:

  offset 0x000  64-word Cortex-M vector table (initial SP, reset vector,
                16 core exceptions, 48 external interrupts)
  offset 0x100  96-byte ASCII banner marking the image as synthetic
  every 4 KiB  32-byte trailer at the end of the block: "SWP-DEMO" magic,
                block index, block count, payload size, image base, block
                address, "DMO1" tag
  everywhere else  deterministic pseudo-random bytes from a 32-bit LCG

Usage:
    python3 scripts/generate-examples.py           # write the five files
    python3 scripts/generate-examples.py --check   # verify files and README
    python3 scripts/generate-examples.py --verbose # also list payload hashes

Requirements: Python 3.9+ standard library only. No timestamps, host names, or
randomness from the environment are used, so repeated runs are byte-identical.
"""

from __future__ import annotations

import argparse
import binascii
import hashlib
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
EXAMPLE_DIR = REPO_ROOT / "examples" / "firmware"
README_PATH = EXAMPLE_DIR / "README.md"

# ---------------------------------------------------------------------------
# Shared layout
# ---------------------------------------------------------------------------

PAYLOAD_SIZE = 256 * 1024
TRAILER_BLOCK_SIZE = 4096
TRAILER_BLOCK_COUNT = PAYLOAD_SIZE // TRAILER_BLOCK_SIZE
TRAILER_SIZE = 32
TRAILER_MAGIC = b"SWP-DEMO"
TRAILER_TAG = b"DMO1"

VECTOR_WORDS = 64
VECTOR_BYTES = VECTOR_WORDS * 4
BANNER_OFFSET = 0x100
BANNER_SIZE = 96

# STM32-flavoured image used by .bin, .hex, .srec and .elf.
STM32_BASE = 0x08000000
STM32_INITIAL_SP = 0x20020000
STM32_SEED = 0x53575031
STM32_BANNER = b"SWProgrammer synthetic demo image | STM32 @ 0x08000000 | NOT bootable"

# RP2040-flavoured image carried by the UF2 container.
RP2040_BASE = 0x10000000
RP2040_INITIAL_SP = 0x20042000
RP2040_SEED = 0x53575032
RP2040_BANNER = b"SWProgrammer synthetic demo image | RP2040 @ 0x10000000 | NOT bootable"

# ELF32/ARM executable details.
ELF_MACHINE_ARM = 40
ELF_TYPE_EXEC = 2
ELF_ENTRY = STM32_BASE + 0x101  # Thumb bit set; code would start at 0x08000100
ELF_LOAD_OFFSET = 0x1000
ELF_LOAD_ALIGN = 0x1000
ELF_FLAGS_EABI5 = 0x05000000

# Intel HEX and Motorola S-record output details.
HEX_BYTES_PER_RECORD = 32
SREC_BYTES_PER_RECORD = 64
SREC_HEADER = b"SWP-DEMO STM32 demo_blinky 256KiB"
HEX_ENTRY = STM32_BASE
SREC_ENTRY = STM32_BASE

# UF2 container details (RP2040 family).
UF2_MAGIC_START0 = 0x0A324655  # "UF2\n"
UF2_MAGIC_START1 = 0x9E5D5157
UF2_MAGIC_END = 0x0AB16F30
UF2_FLAG_FAMILY_ID = 0x00002000
UF2_FAMILY_RP2040 = 0xE48BFF56
UF2_BLOCK_SIZE = 512
UF2_PAYLOAD_SIZE = 256
UF2_TARGET_BASE = RP2040_BASE
UF2_BLOCK_COUNT = PAYLOAD_SIZE // UF2_PAYLOAD_SIZE


@dataclass(frozen=True)
class Flavor:
    """Description of one synthetic Cortex-M image flavour."""

    name: str
    base_address: int
    initial_sp: int
    seed: int
    banner: bytes


@dataclass(frozen=True)
class GeneratedFile:
    """One output file plus the metadata printed and verified for it."""

    name: str
    data: bytes
    format_name: str
    base_address: int
    entry_point: int | None
    payload_size: int
    backend: str


STM32_FLAVOR = Flavor(
    name="STM32",
    base_address=STM32_BASE,
    initial_sp=STM32_INITIAL_SP,
    seed=STM32_SEED,
    banner=STM32_BANNER,
)
RP2040_FLAVOR = Flavor(
    name="RP2040",
    base_address=RP2040_BASE,
    initial_sp=RP2040_INITIAL_SP,
    seed=RP2040_SEED,
    banner=RP2040_BANNER,
)


# ---------------------------------------------------------------------------
# Deterministic payload generation
# ---------------------------------------------------------------------------


def lcg_stream(seed: int, size: int) -> bytes:
    """Return `size` deterministic pseudo-random bytes (Numerical Recipes LCG).

    Each 32-bit state is emitted little-endian and becomes the next state's
    input. The generator is fixed and documented so payloads can be reproduced
    without this script.
    """
    if size % 4 != 0:
        raise ValueError("LCG stream size must be a multiple of 4 bytes")
    state = seed & 0xFFFFFFFF
    out = bytearray(size)
    for offset in range(0, size, 4):
        state = (state * 1664525 + 1013904223) & 0xFFFFFFFF
        struct.pack_into("<I", out, offset, state)
    return bytes(out)


def vector_table(flavor: Flavor) -> list[int]:
    """Build a 64-entry Cortex-M vector table for a synthetic image.

    Entry 0 is the initial stack pointer and entry 1 is the reset vector with
    the Thumb bit set (base + 0x101). Implemented exception and interrupt
    vectors point at the same shared entry; reserved and unused entries are 0.
    """
    handler = flavor.base_address + 0x101
    core = [
        flavor.initial_sp,  # initial main stack pointer
        handler,            # reset
        handler,            # NMI
        handler,            # HardFault
        handler,            # MemManage
        handler,            # BusFault
        handler,            # UsageFault
        0, 0, 0, 0,         # reserved
        handler,            # SVCall
        0,                  # DebugMonitor (reserved here)
        0,                  # reserved
        handler,            # PendSV
        handler,            # SysTick
    ]
    if len(core) != 16:
        raise AssertionError("core exception table must contain 16 entries")
    interrupts = [handler] * 16 + [0] * (48 - 16)
    return core + interrupts


def block_trailer(index: int, flavor: Flavor) -> bytes:
    """Return the 32-byte trailer written at the end of each 4 KiB block."""
    block_address = flavor.base_address + index * TRAILER_BLOCK_SIZE
    return struct.pack(
        "<8sIIIII4s",
        TRAILER_MAGIC,
        index,
        TRAILER_BLOCK_COUNT,
        PAYLOAD_SIZE,
        flavor.base_address,
        block_address,
        TRAILER_TAG,
    )


def build_payload(flavor: Flavor) -> bytes:
    """Build one 256 KiB synthetic image payload."""
    payload = bytearray(lcg_stream(flavor.seed, PAYLOAD_SIZE))

    table = vector_table(flavor)
    struct.pack_into(f"<{len(table)}I", payload, 0, *table)

    banner = flavor.banner
    if len(banner) > BANNER_SIZE:
        raise ValueError(f"banner for {flavor.name} is longer than {BANNER_SIZE} bytes")
    payload[BANNER_OFFSET : BANNER_OFFSET + BANNER_SIZE] = banner.ljust(BANNER_SIZE, b"\x00")

    for index in range(TRAILER_BLOCK_COUNT):
        offset = (index + 1) * TRAILER_BLOCK_SIZE - TRAILER_SIZE
        payload[offset : offset + TRAILER_SIZE] = block_trailer(index, flavor)

    return bytes(payload)


# ---------------------------------------------------------------------------
# Format encoders
# ---------------------------------------------------------------------------


def intel_hex_record(record_type: int, address: int, data: bytes) -> str:
    """Encode one Intel HEX record (checksum included, no line terminator)."""
    if not 0 <= address <= 0xFFFF:
        raise ValueError("Intel HEX record address must fit in 16 bits")
    fields = bytes([len(data), (address >> 8) & 0xFF, address & 0xFF, record_type]) + data
    checksum = (-sum(fields)) & 0xFF
    return ":" + fields.hex().upper() + f"{checksum:02X}"


def intel_hex(payload: bytes, base: int, entry: int, bytes_per_record: int = HEX_BYTES_PER_RECORD) -> bytes:
    """Encode a payload as Intel HEX with type 04, data, type 05 and EOF."""
    if base % 0x10000 != 0:
        raise ValueError("HEX base address must be 64 KiB aligned")
    lines: list[str] = []
    for page_start in range(0, len(payload), 0x10000):
        page = payload[page_start : page_start + 0x10000]
        page_address = base + page_start
        lines.append(
            intel_hex_record(0x04, 0, struct.pack(">H", (page_address >> 16) & 0xFFFF))
        )
        for offset in range(0, len(page), bytes_per_record):
            lines.append(
                intel_hex_record(
                    0x00,
                    (page_address + offset) & 0xFFFF,
                    page[offset : offset + bytes_per_record],
                )
            )
    lines.append(intel_hex_record(0x05, 0, struct.pack(">I", entry)))
    lines.append(intel_hex_record(0x01, 0, b""))
    return ("\n".join(lines) + "\n").encode("ascii")


def srec_line(record_type: int, address: int, address_bytes: int, data: bytes) -> str:
    """Encode one Motorola S-record line (checksum included, no terminator)."""
    count = address_bytes + len(data) + 1
    if count > 0xFF:
        raise ValueError("S-record byte count exceeds one byte")
    fields = bytes([count]) + address.to_bytes(address_bytes, "big") + data
    checksum = (~sum(fields)) & 0xFF
    return f"S{record_type}" + fields.hex().upper() + f"{checksum:02X}"


def motorola_srec(
    payload: bytes,
    base: int,
    entry: int,
    header: bytes = SREC_HEADER,
    bytes_per_record: int = SREC_BYTES_PER_RECORD,
) -> bytes:
    """Encode a payload as S0 header, S3 data, S5 count and S7 entry records."""
    lines: list[str] = [srec_line(0, 0, 2, header)]
    records = 0
    for offset in range(0, len(payload), bytes_per_record):
        lines.append(
            srec_line(3, base + offset, 4, payload[offset : offset + bytes_per_record])
        )
        records += 1
    if records <= 0xFFFF:
        lines.append(srec_line(5, records, 2, b""))
    elif records <= 0xFFFFFF:
        lines.append(srec_line(6, records, 3, b""))
    else:
        raise ValueError("too many S-record data records")
    lines.append(srec_line(7, entry, 4, b""))
    return ("\n".join(lines) + "\n").encode("ascii")


def elf32_arm(
    payload: bytes,
    base: int,
    entry: int,
    load_offset: int = ELF_LOAD_OFFSET,
    flags: int = ELF_FLAGS_EABI5,
) -> bytes:
    """Build a minimal ELF32 little-endian ARM executable with one PT_LOAD."""
    identification = b"\x7fELF" + bytes([1, 1, 1, 0, 0]) + b"\x00" * 7
    header = identification + struct.pack(
        "<HHIIIIIHHHHHH",
        ELF_TYPE_EXEC,      # e_type
        ELF_MACHINE_ARM,    # e_machine
        1,                  # e_version
        entry,              # e_entry
        52,                 # e_phoff (immediately after the ELF header)
        0,                  # e_shoff (no section header table)
        flags,              # e_flags
        52,                 # e_ehsize
        32,                 # e_phentsize
        1,                  # e_phnum
        40,                 # e_shentsize (unused)
        0,                  # e_shnum
        0,                  # e_shstrndx
    )
    if len(header) != 52:
        raise AssertionError("ELF32 header must be 52 bytes")
    program_header = struct.pack(
        "<IIIIIIII",
        1,                  # p_type = PT_LOAD
        load_offset,        # p_offset
        base,               # p_vaddr
        base,               # p_paddr (loader uses this for ET_EXEC)
        len(payload),       # p_filesz
        len(payload),       # p_memsz
        0x5,                # p_flags = PF_R | PF_X
        ELF_LOAD_ALIGN,     # p_align
    )
    if len(program_header) != 32:
        raise AssertionError("ELF32 program header must be 32 bytes")

    image = bytearray(header + program_header)
    if len(image) > load_offset:
        raise ValueError("ELF headers overlap the load segment offset")
    image += b"\x00" * (load_offset - len(image))
    image += payload
    return bytes(image)


def uf2_image(
    payload: bytes,
    base: int,
    family: int = UF2_FAMILY_RP2040,
    flags: int = UF2_FLAG_FAMILY_ID,
) -> bytes:
    """Wrap a payload in contiguous 256-byte-payload UF2 blocks."""
    if len(payload) % UF2_PAYLOAD_SIZE != 0:
        raise ValueError("UF2 payload size must be a multiple of 256 bytes")
    block_count = len(payload) // UF2_PAYLOAD_SIZE
    image = bytearray()
    for index in range(block_count):
        block = bytearray(UF2_BLOCK_SIZE)
        struct.pack_into(
            "<IIIIIIII",
            block,
            0,
            UF2_MAGIC_START0,
            UF2_MAGIC_START1,
            flags,
            base + index * UF2_PAYLOAD_SIZE,
            UF2_PAYLOAD_SIZE,
            index,
            block_count,
            family,
        )
        start = index * UF2_PAYLOAD_SIZE
        block[32 : 32 + UF2_PAYLOAD_SIZE] = payload[start : start + UF2_PAYLOAD_SIZE]
        struct.pack_into("<I", block, 508, UF2_MAGIC_END)
        image += block
    return bytes(image)


# ---------------------------------------------------------------------------
# Hashing and output metadata
# ---------------------------------------------------------------------------


def sha256_hex(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def crc32_text(data: bytes) -> str:
    """CRC-32/ISO-HDLC as 0x%08X, matching the application's display."""
    return f"0x{binascii.crc32(data) & 0xFFFFFFFF:08X}"


def build_files() -> tuple[list[GeneratedFile], bytes, bytes]:
    """Build the five example files plus the two payloads."""
    stm32_payload = build_payload(STM32_FLAVOR)
    rp2040_payload = build_payload(RP2040_FLAVOR)

    files = [
        GeneratedFile(
            name="demo_blinky.bin",
            data=stm32_payload,
            format_name="Raw binary",
            base_address=STM32_BASE,
            entry_point=None,
            payload_size=len(stm32_payload),
            backend="Simulator; STM32 UART (load address 0x08000000); OpenOCD (0x08000000)",
        ),
        GeneratedFile(
            name="demo_blinky.hex",
            data=intel_hex(stm32_payload, STM32_BASE, HEX_ENTRY),
            format_name="Intel HEX",
            base_address=STM32_BASE,
            entry_point=HEX_ENTRY,
            payload_size=len(stm32_payload),
            backend="Simulator; STM32 UART; OpenOCD",
        ),
        GeneratedFile(
            name="demo_blinky.srec",
            data=motorola_srec(stm32_payload, STM32_BASE, SREC_ENTRY),
            format_name="Motorola S-record",
            base_address=STM32_BASE,
            entry_point=SREC_ENTRY,
            payload_size=len(stm32_payload),
            backend="Simulator; STM32 UART; OpenOCD",
        ),
        GeneratedFile(
            name="demo_blinky.elf",
            data=elf32_arm(stm32_payload, STM32_BASE, ELF_ENTRY),
            format_name="ELF32 ARM executable",
            base_address=STM32_BASE,
            entry_point=ELF_ENTRY,
            payload_size=len(stm32_payload),
            backend="Simulator; STM32 UART; OpenOCD",
        ),
        GeneratedFile(
            name="demo_blinky.uf2",
            data=uf2_image(rp2040_payload, UF2_TARGET_BASE),
            format_name="UF2 (RP2040)",
            base_address=UF2_TARGET_BASE,
            entry_point=None,
            payload_size=len(rp2040_payload),
            backend="UF2 bootloader volume (RP2040/RP2350 BOOTSEL)",
        ),
    ]
    return files, stm32_payload, rp2040_payload


# ---------------------------------------------------------------------------
# Commands
# ---------------------------------------------------------------------------


def print_summary(
    files: list[GeneratedFile], stm32_payload: bytes, rp2040_payload: bytes, verbose: bool
) -> None:
    print("Synthetic example firmware (NOT bootable; do not flash to real hardware expecting it to run)")
    print()
    print(f"{'file':<20} {'format':<24} {'bytes':>7}  {'SHA-256':<64}  CRC-32")
    for item in files:
        print(
            f"{item.name:<20} {item.format_name:<24} {len(item.data):>7}  "
            f"{sha256_hex(item.data)}  {crc32_text(item.data)}"
        )
    print()
    print(f"STM32 payload (bin/hex/srec/elf): {len(stm32_payload)} bytes, "
          f"sha256 {sha256_hex(stm32_payload)}, crc32 {crc32_text(stm32_payload)}")
    print(f"RP2040 payload (uf2):             {len(rp2040_payload)} bytes, "
          f"sha256 {sha256_hex(rp2040_payload)}, crc32 {crc32_text(rp2040_payload)}")
    if verbose:
        print()
        print("Derived values: ELF entry 0x08000101; HEX/SREC entry 0x08000000; "
              "UF2 family 0xE48BFF56; UF2 blocks 1024.")


def write_files(files: list[GeneratedFile]) -> None:
    EXAMPLE_DIR.mkdir(parents=True, exist_ok=True)
    for item in files:
        (EXAMPLE_DIR / item.name).write_bytes(item.data)


def check_files(
    files: list[GeneratedFile], stm32_payload: bytes, rp2040_payload: bytes, verbose: bool
) -> int:
    """Verify files on disk and the hashes recorded in examples/firmware/README.md."""
    problems: list[str] = []

    for item in files:
        path = EXAMPLE_DIR / item.name
        if not path.exists():
            problems.append(f"missing file: {item.name}")
            continue
        existing = path.read_bytes()
        if existing != item.data:
            problems.append(
                f"{item.name} differs from a deterministic regeneration "
                f"(disk sha256 {sha256_hex(existing)}, expected {sha256_hex(item.data)})"
            )

    expected_names = {item.name for item in files} | {"README.md"}
    present = {path.name for path in EXAMPLE_DIR.iterdir() if path.is_file()}
    for extra in sorted(present - expected_names):
        problems.append(f"unexpected file in examples/firmware: {extra}")

    if not README_PATH.exists():
        problems.append("missing README.md")
    else:
        readme = README_PATH.read_text(encoding="utf-8")
        for item in files:
            digest = sha256_hex(item.data)
            crc = crc32_text(item.data)
            if digest not in readme:
                problems.append(f"README.md does not record the SHA-256 of {item.name}")
            if crc not in readme:
                problems.append(f"README.md does not record the CRC-32 of {item.name}")
            if f"{len(item.data):,}" not in readme and str(len(item.data)) not in readme:
                problems.append(f"README.md does not record the size of {item.name}")

    if problems:
        print("examples/firmware verification FAILED:", file=sys.stderr)
        for problem in problems:
            print(f"  - {problem}", file=sys.stderr)
        return 1
    print(f"OK: {len(files)} synthetic example firmware files match a deterministic regeneration")
    print("OK: examples/firmware/README.md records every file's size, SHA-256 and CRC-32")
    if verbose:
        print(f"STM32 payload sha256 {sha256_hex(stm32_payload)} crc32 {crc32_text(stm32_payload)}")
        print(f"RP2040 payload sha256 {sha256_hex(rp2040_payload)} crc32 {crc32_text(rp2040_payload)}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Generate or verify SWProgrammer's synthetic example firmware images"
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="verify existing files and README.md hashes without writing anything",
    )
    parser.add_argument(
        "--verbose", action="store_true", help="print payload hashes and derived constants"
    )
    args = parser.parse_args(argv)

    files, stm32_payload, rp2040_payload = build_files()

    if args.check:
        return check_files(files, stm32_payload, rp2040_payload, args.verbose)

    write_files(files)
    print_summary(files, stm32_payload, rp2040_payload, args.verbose)
    print()
    print(f"Wrote {len(files)} files to {EXAMPLE_DIR.relative_to(REPO_ROOT)}/")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
