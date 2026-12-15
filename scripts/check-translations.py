#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Validate SWProgrammer Qt translation catalogs.

Checks that every catalog expected by LanguageManager exists, parses, is
complete, preserves printf-style placeholders, and has no unfinished entries.
Optionally compiles catalogs with lrelease to catch format errors.

Usage:
    python3 scripts/check-translations.py [--allow-missing] [--compile]

Set the LRELEASE environment variable or pass --lrelease when Qt's lrelease is
not on PATH.
"""

from __future__ import annotations

import argparse
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parent.parent
I18N_DIR = ROOT / "i18n"

LANGUAGES = [
    "be", "ca", "cs", "da", "de", "el", "eo", "es", "fi", "fr", "hu", "id",
    "it", "ja", "ka", "ko", "nb", "nl", "pl", "pt_BR", "pt_PT", "ro", "ru",
    "sr", "sv", "th", "tr", "uk", "vi", "zh_CN", "zh_TW",
]

# Strings that are legitimately identical to the English source in some
# languages: brand names, protocol names, acronyms, units, and pure placeholders.
ALLOW_IDENTICAL_SOURCES = {
    "SWProgrammer",
    "Qt",
    "SHA-256",
    "CRC-32",
    "UF2",
    "ELF",
    "BIN",
    "HEX",
    "SREC",
    "OpenOCD",
    "STM32",
    "AVR",
    "STK500",
    "SWD",
    "JTAG",
    "UART",
    "USB",
    "PID",
    "VID",
    "MHz",
    "kB/s",
    "MB",
    "KB",
    "MiB",
    "B",
    "s",
    "ms",
    "U2F",
    "C++",
    "QML",
    "Qt %1",
    "Qt 6",
    "SWProgrammer %1",
    "MIT",
    ", ",
    "OpenOCD: %1",
    "OpenOCD : %1",
    "OpenOCD：%1",
}

PLACEHOLDER_RE = re.compile(r"%(?:(\d+)|\d*\.\d+[fF]|n|%)")


def placeholders(text: str) -> list[str]:
    found: list[str] = []
    for match in PLACEHOLDER_RE.finditer(text):
        token = match.group(0)
        if token == "%%":
            continue
        if token.startswith("%") and token[1:].isdigit():
            found.append("%" + match.group(1))
        else:
            found.append(token)
    return found


def check_catalog(path: pathlib.Path) -> dict:
    result = {
        "path": path,
        "messages": 0,
        "translated": 0,
        "unfinished": 0,
        "empty": 0,
        "placeholder_errors": [],
        "identical": [],
        "errors": [],
    }
    try:
        tree = ET.parse(path)
    except ET.ParseError as error:
        result["errors"].append(f"XML parse error: {error}")
        return result

    root = tree.getroot()
    for message in root.iter("message"):
        source_el = message.find("source")
        translation_el = message.find("translation")
        if source_el is None or translation_el is None:
            continue
        source = (source_el.text or "").strip()
        translation = (translation_el.text or "").strip()
        kind = translation_el.attrib.get("type", "")
        if kind in {"vanished", "obsolete"}:
            continue
        result["messages"] += 1
        if kind == "unfinished":
            result["unfinished"] += 1
            continue
        if not translation:
            result["empty"] += 1
            continue
        result["translated"] += 1

        src_ph = placeholders(source)
        dst_ph = placeholders(translation)
        if sorted(src_ph) != sorted(dst_ph):
            result["placeholder_errors"].append((source, translation, src_ph, dst_ph))

        if source and source == translation and source not in ALLOW_IDENTICAL_SOURCES:
            result["identical"].append(source)
    return result


def find_lrelease(explicit: str | None) -> str:
    if explicit:
        return explicit if pathlib.Path(explicit).is_file() else ""
    from_env = os.environ.get("LRELEASE", "")
    if from_env and pathlib.Path(from_env).is_file():
        return from_env
    candidate = shutil.which("lrelease")
    if candidate:
        return candidate
    for fallback in (
        "/usr/lib/qt6/bin/lrelease",
        "/usr/local/opt/qt/bin/lrelease",
        "/opt/homebrew/opt/qt/bin/lrelease",
    ):
        if pathlib.Path(fallback).is_file():
            return fallback
    return ""


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--allow-missing", action="store_true",
                        help="Warn instead of failing for absent catalogs")
    parser.add_argument("--compile", action="store_true",
                        help="Compile catalogs with lrelease into a temporary directory")
    parser.add_argument("--lrelease", help="Path to the lrelease executable")
    parser.add_argument("--languages", default="",
                        help="Comma-separated subset of language codes to check (default: all)")
    args = parser.parse_args()

    selected_languages = LANGUAGES
    if args.languages.strip():
        selected_languages = [code.strip() for code in args.languages.split(",") if code.strip()]
        unknown = [code for code in selected_languages if code not in LANGUAGES]
        if unknown:
            print(f"error: unknown language code(s): {', '.join(unknown)}", file=sys.stderr)
            return 2

    errors: list[str] = []
    warnings: list[str] = []
    total_messages = 0
    total_translated = 0

    for code in selected_languages:
        path = I18N_DIR / f"swprogrammer_{code}.ts"
        if not path.is_file():
            message = f"{code}: missing catalog {path.relative_to(ROOT)}"
            if args.allow_missing:
                warnings.append(message)
            else:
                errors.append(message)
            continue
        result = check_catalog(path)
        total_messages += result["messages"]
        total_translated += result["translated"]
        for error in result["errors"]:
            errors.append(f"{code}: {error}")
        for source, translation, src_ph, dst_ph in result["placeholder_errors"]:
            errors.append(
                f"{code}: placeholder mismatch: {src_ph} -> {dst_ph} | "
                f"{source!r} -> {translation!r}"
            )
        if result["unfinished"]:
            errors.append(f"{code}: {result['unfinished']} unfinished message(s)")
        if result["empty"]:
            errors.append(f"{code}: {result['empty']} empty translation(s)")
        if result["identical"]:
            preview = ", ".join(repr(item) for item in result["identical"][:5])
            warnings.append(f"{code}: {len(result['identical'])} identical-to-English: {preview}")
        status = "ok" if not result["errors"] and not result["unfinished"] and not result["empty"] else "FAIL"
        print(
            f"{code:5s} {status:4s} {result['translated']:4d}/{result['messages']:<4d} translated"
            + (f", {len(result['placeholder_errors'])} placeholder issue(s)" if result["placeholder_errors"] else "")
        )

    if args.compile:
        lrelease = find_lrelease(args.lrelease)
        if not lrelease:
            errors.append("lrelease not found; cannot compile catalogs")
        else:
            with tempfile.TemporaryDirectory(prefix="swp-lrelease-") as temp_dir:
                for code in selected_languages:
                    path = I18N_DIR / f"swprogrammer_{code}.ts"
                    if not path.is_file():
                        continue
                    output = pathlib.Path(temp_dir) / f"swprogrammer_{code}.qm"
                    completed = subprocess.run(
                        [lrelease, "-silent", str(path), "-qm", str(output)],
                        capture_output=True,
                        text=True,
                    )
                    if completed.returncode != 0 or not output.is_file():
                        errors.append(
                            f"{code}: lrelease failed: {completed.stderr.strip() or completed.stdout.strip()}"
                        )

    for warning in warnings:
        print(f"warning: {warning}", file=sys.stderr)
    for error in errors:
        print(f"error: {error}", file=sys.stderr)

    if total_messages:
        print(f"Total: {total_translated}/{total_messages} translated across {len(selected_languages)} language(s)")
    if errors:
        print(f"FAILED with {len(errors)} error(s)", file=sys.stderr)
        return 1
    print("All translation checks passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

