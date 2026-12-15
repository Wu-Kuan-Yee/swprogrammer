#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Update Qt Linguist .ts catalogs from the source tree.

Extracts user-visible strings from C++ and QML using lupdate, then normalizes
the <TS language="..."> attribute to the locale tag used by SWProgrammer's
LanguageManager. Existing translations are preserved; new strings are added as
unfinished for translators.

Usage:
    python3 scripts/update-translations.py [--lupdate PATH]

Set the LUPDATE environment variable or pass --lupdate when Qt's lupdate is not
on PATH.
"""

from __future__ import annotations

import argparse
import os
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
I18N_DIR = ROOT / "i18n"

# Translation code -> canonical TS language attribute. The file basename always
# uses the translation code because LanguageManager loads
# qrc:/i18n/swprogrammer_<code>.qm.
LANGUAGES = {
    "be": "be_BY",
    "ca": "ca_ES",
    "cs": "cs_CZ",
    "da": "da_DK",
    "de": "de_DE",
    "el": "el_GR",
    "eo": "eo",
    "es": "es_ES",
    "fi": "fi_FI",
    "fr": "fr_FR",
    "hu": "hu_HU",
    "id": "id_ID",
    "it": "it_IT",
    "ja": "ja_JP",
    "ka": "ka_GE",
    "ko": "ko_KR",
    "nb": "nb_NO",
    "nl": "nl_NL",
    "pl": "pl_PL",
    "pt_BR": "pt_BR",
    "pt_PT": "pt_PT",
    "ro": "ro_RO",
    "ru": "ru_RU",
    "sr": "sr_RS",
    "sv": "sv_SE",
    "th": "th_TH",
    "tr": "tr_TR",
    "uk": "uk_UA",
    "vi": "vi_VN",
    "zh_CN": "zh_CN",
    "zh_TW": "zh_TW",
}


def find_lupdate(explicit: str | None) -> str:
    candidates = []
    if explicit:
        candidates.append(explicit)
    if os.environ.get("LUPDATE"):
        candidates.append(os.environ["LUPDATE"])
    env_path = pathlib.Path(shutil.which("lupdate") or "")
    if str(env_path):
        candidates.append(str(env_path))
    # Common Qt installation locations (non-exhaustive; PATH or --lupdate is
    # preferred). These are generic directories, never host-specific.
    candidates += [
        "/usr/lib/qt6/bin/lupdate",
        "/usr/lib/qt6/bin/lupdate-qt6",
        "/usr/local/opt/qt/bin/lupdate",
        "/opt/homebrew/opt/qt/bin/lupdate",
        "C:/Qt/6.8.3/msvc2022_64/bin/lupdate.exe",
    ]
    for candidate in candidates:
        if candidate and pathlib.Path(candidate).is_file():
            return candidate
    return ""


def normalize_language_attribute(path: pathlib.Path, locale_tag: str) -> None:
    text = path.read_text(encoding="utf-8")
    updated, count = re.subn(
        r'(<TS\b[^>]*\blanguage=")[^"]*(")',
        rf"\g<1>{locale_tag}\g<2>",
        text,
        count=1,
    )
    if count == 0:
        updated = text.replace("<TS ", f'<TS language="{locale_tag}" ', 1)
    if updated != text:
        path.write_text(updated, encoding="utf-8", newline="\n")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lupdate", help="Path to the lupdate executable")
    args = parser.parse_args()

    lupdate = find_lupdate(args.lupdate)
    if not lupdate:
        print(
            "error: lupdate was not found. Install Qt LinguistTools or pass --lupdate PATH.",
            file=sys.stderr,
        )
        return 2

    I18N_DIR.mkdir(parents=True, exist_ok=True)
    ts_paths = [I18N_DIR / f"swprogrammer_{code}.ts" for code in LANGUAGES]
    command = [
        lupdate,
        "-locations",
        "none",
        "-no-obsolete",
        str(ROOT / "src"),
        "-ts",
        *[str(path) for path in ts_paths],
    ]
    print("Running:", " ".join(command))
    completed = subprocess.run(command, cwd=ROOT)
    if completed.returncode != 0:
        print(f"error: lupdate failed with exit code {completed.returncode}", file=sys.stderr)
        return completed.returncode

    for code, locale_tag in LANGUAGES.items():
        normalize_language_attribute(I18N_DIR / f"swprogrammer_{code}.ts", locale_tag)

    print(f"Updated {len(ts_paths)} catalogs in {I18N_DIR.relative_to(ROOT)}/")
    print("Next: run python3 scripts/check-translations.py")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

