#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Export unfinished translation messages and apply translated JSON back.

This helper keeps batch translation work fast and safe: translators work from a
compact JSON inventory instead of editing XML by hand. Placeholders are
validated before a translation is written into the catalog.

Examples:
    # Export all unfinished messages of a catalog (ids are 0..N-1):
    python3 scripts/apply-translations.py export --lang de --out /tmp/de.json

    # Write /tmp/de.out.json as {"0": "...", "1": "..."} (object mapping the
    # exported ids to translations; an array of {id, translation} objects is
    # also accepted), then apply it:
    python3 scripts/apply-translations.py apply --lang de --input /tmp/de.out.json

    # Check what remains:
    python3 scripts/apply-translations.py status --lang de
"""

from __future__ import annotations

import argparse
import json
import pathlib
import re
import sys
import xml.etree.ElementTree as ET
from xml.sax.saxutils import escape

ROOT = pathlib.Path(__file__).resolve().parent.parent
I18N_DIR = ROOT / "i18n"

LANGUAGES = [
    "be", "ca", "cs", "da", "de", "el", "eo", "es", "fi", "fr", "hu", "id",
    "it", "ja", "ka", "ko", "nb", "nl", "pl", "pt_BR", "pt_PT", "ro", "ru",
    "sr", "sv", "th", "tr", "uk", "vi", "zh_CN", "zh_TW",
]
LOCALE_TAGS = {
    "be": "be_BY", "ca": "ca_ES", "cs": "cs_CZ", "da": "da_DK", "de": "de_DE",
    "el": "el_GR", "eo": "eo", "es": "es_ES", "fi": "fi_FI", "fr": "fr_FR",
    "hu": "hu_HU", "id": "id_ID", "it": "it_IT", "ja": "ja_JP", "ka": "ka_GE",
    "ko": "ko_KR", "nb": "nb_NO", "nl": "nl_NL", "pl": "pl_PL", "pt_BR": "pt_BR",
    "pt_PT": "pt_PT", "ro": "ro_RO", "ru": "ru_RU", "sr": "sr_RS", "sv": "sv_SE",
    "th": "th_TH", "tr": "tr_TR", "uk": "uk_UA", "vi": "vi_VN", "zh_CN": "zh_CN",
    "zh_TW": "zh_TW",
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


def catalog_path(code: str) -> pathlib.Path:
    return I18N_DIR / f"swprogrammer_{code}.ts"


def parse_catalog(path: pathlib.Path) -> ET.ElementTree:
    return ET.parse(path)


def is_unfinished(translation_el: ET.Element | None) -> bool:
    if translation_el is None:
        return True
    if translation_el.attrib.get("type") in {"unfinished", "vanished", "obsolete"}:
        return True
    return not (translation_el.text or "").strip()


def message_entries(root: ET.Element) -> list[tuple[str, ET.Element, ET.Element, ET.Element]]:
    entries = []
    for context in root.findall("context"):
        name = (context.findtext("name") or "").strip()
        for message in context.findall("message"):
            source_el = message.find("source")
            translation_el = message.find("translation")
            if source_el is None or translation_el is None:
                continue
            entries.append((name, message, source_el, translation_el))
    return entries


def write_catalog(root: ET.Element, locale_tag: str, path: pathlib.Path) -> None:
    lines: list[str] = [
        '<?xml version="1.0" encoding="utf-8"?>',
        "<!DOCTYPE TS>",
        f'<TS version="2.1" language="{escape(locale_tag)}">',
    ]
    for context in root.findall("context"):
        name = context.findtext("name") or ""
        lines.append("<context>")
        lines.append(f"    <name>{escape(name)}</name>")
        for message in context.findall("message"):
            lines.append("    <message>")
            for child in list(message):
                tag = child.tag
                if tag == "translation":
                    kind = child.attrib.get("type", "")
                    attrs = ""
                    if kind in {"unfinished", "vanished", "obsolete"}:
                        attrs = f' type="{kind}"'
                    text = child.text or ""
                    lines.append(f"        <translation{attrs}>{escape(text)}</translation>")
                else:
                    attrs = "".join(
                        f' {key}="{escape(str(value), {chr(34): "&quot;"})}"'
                        for key, value in child.attrib.items()
                    )
                    text = child.text or ""
                    lines.append(f"        <{tag}{attrs}>{escape(text)}</{tag}>")
            lines.append("    </message>")
        lines.append("</context>")
    lines.append("</TS>")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def find_unfinished(root: ET.Element) -> list[tuple[str, str]]:
    result = []
    for context_name, _message, source_el, translation_el in message_entries(root):
        if is_unfinished(translation_el):
            result.append((context_name, source_el.text or ""))
    return result


def cmd_export(args: argparse.Namespace) -> int:
    path = catalog_path(args.lang)
    if not path.is_file():
        print(f"error: catalog not found: {path}", file=sys.stderr)
        return 2
    tree = parse_catalog(path)
    root = tree.getroot()
    entries = message_entries(root)
    inventory = []
    for index, (context_name, _message, source_el, translation_el) in enumerate(entries):
        if args.all or is_unfinished(translation_el):
            inventory.append({
                "id": index,
                "context": context_name,
                "source": source_el.text or "",
                "translation": (translation_el.text or "") if not is_unfinished(translation_el) else "",
            })
    payload = json.dumps(inventory, ensure_ascii=False, indent=2) + "\n"
    if args.out:
        out_path = pathlib.Path(args.out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(payload, encoding="utf-8")
        print(f"Exported {len(inventory)} message(s) for {args.lang} to {out_path}")
    else:
        sys.stdout.write(payload)
    return 0


def load_translations(input_path: pathlib.Path) -> dict[int, str]:
    data = json.loads(input_path.read_text(encoding="utf-8"))
    translations: dict[int, str] = {}
    if isinstance(data, dict):
        raw = data.get("translations", data)
        if isinstance(raw, dict):
            for key, value in raw.items():
                if not isinstance(value, str):
                    raise ValueError(f"translation for id {key!r} must be a string")
                translations[int(key)] = value
        elif isinstance(raw, list):
            for value in raw:
                if not isinstance(value, dict) or "id" not in value or "translation" not in value:
                    raise ValueError("list entries must be objects with 'id' and 'translation'")
                translations[int(value["id"])] = str(value["translation"])
        else:
            raise ValueError("JSON object must map ids to strings")
    elif isinstance(data, list):
        for index, value in enumerate(data):
            if isinstance(value, dict):
                if "id" in value and "translation" in value:
                    translations[int(value["id"])] = str(value["translation"])
                elif "translation" in value:
                    translations[index] = str(value["translation"])
                else:
                    raise ValueError(f"entry {index} has no 'translation'")
            else:
                raise ValueError(
                    "array entries must be objects with 'id' and 'translation'; "
                    "use an object mapping exported ids to strings for compact input"
                )
    else:
        raise ValueError("translation JSON must be an object or array")
    return translations


def cmd_apply(args: argparse.Namespace) -> int:
    path = catalog_path(args.lang)
    if not path.is_file():
        print(f"error: catalog not found: {path}", file=sys.stderr)
        return 2
    input_path = pathlib.Path(args.input)
    if not input_path.is_file():
        print(f"error: input file not found: {input_path}", file=sys.stderr)
        return 2
    try:
        translations = load_translations(input_path)
    except (ValueError, json.JSONDecodeError) as error:
        print(f"error: could not read translations: {error}", file=sys.stderr)
        return 2

    tree = parse_catalog(path)
    root = tree.getroot()
    entries = message_entries(root)
    applied = 0
    skipped = 0
    errors: list[str] = []
    known_ids = set(range(len(entries)))
    unknown_ids = sorted(set(translations) - known_ids)
    if unknown_ids:
        print(f"error: translation ids not present in the catalog: {unknown_ids[:10]}", file=sys.stderr)
        return 2
    for index, (context_name, _message, source_el, translation_el) in enumerate(entries):
        if index not in translations:
            continue
        source = source_el.text or ""
        raw = translations[index]
        translation = raw.strip()
        if not translation:
            errors.append(f"id {index} ({context_name}): empty translation for {source!r}")
            continue
        src_ph = placeholders(source)
        dst_ph = placeholders(translation)
        if sorted(src_ph) != sorted(dst_ph):
            errors.append(
                f"id {index} ({context_name}): placeholder mismatch {src_ph} -> {dst_ph} | {source!r}"
            )
            continue
        # Preserve whitespace-significant source entries such as the ", " list
        # separator. Translators often submit the visibly identical bare comma;
        # restore the source spacing when the stripped text matches.
        whitespace_significant = source != source.strip()
        value = raw
        if whitespace_significant and translation == source.strip():
            value = source
        translation_el.text = value
        translation_el.attrib.pop("type", None)
        applied += 1

    if applied:
        root.attrib["language"] = LOCALE_TAGS.get(args.lang, args.lang)
        write_catalog(root, LOCALE_TAGS.get(args.lang, args.lang), path)

    remaining = find_unfinished(root)
    print(f"{args.lang}: applied {applied} translation(s); {len(remaining)} unfinished remain")
    for error in errors:
        print(f"error: {error}", file=sys.stderr)
    if args.show_missing and remaining:
        for context_name, source in remaining[: args.show_missing]:
            print(f"  missing [{context_name}] {source}")
    if errors:
        return 1
    if remaining:
        return 0 if args.partial else 1
    return 0


def cmd_status(args: argparse.Namespace) -> int:
    path = catalog_path(args.lang)
    if not path.is_file():
        print(f"error: catalog not found: {path}", file=sys.stderr)
        return 2
    root = parse_catalog(path).getroot()
    remaining = find_unfinished(root)
    total = len(message_entries(root))
    print(f"{args.lang}: {total - len(remaining)}/{total} translated; {len(remaining)} unfinished")
    if args.show_missing:
        for context_name, source in remaining[: args.show_missing]:
            print(f"  [{context_name}] {source}")
    return 0 if not remaining else 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)

    export_parser = subparsers.add_parser("export", help="Export messages as JSON")
    export_parser.add_argument("--lang", required=True, choices=LANGUAGES)
    export_parser.add_argument("--out", help="Output JSON path (default: stdout)")
    export_parser.add_argument("--all", action="store_true", help="Include already translated messages")
    export_parser.set_defaults(func=cmd_export)

    apply_parser = subparsers.add_parser("apply", help="Apply translated JSON to a catalog")
    apply_parser.add_argument("--lang", required=True, choices=LANGUAGES)
    apply_parser.add_argument("--input", required=True, help="Translation JSON file")
    apply_parser.add_argument("--partial", action="store_true", help="Succeed even if messages remain unfinished")
    apply_parser.add_argument("--show-missing", type=int, default=5, help="How many missing messages to print")
    apply_parser.set_defaults(func=cmd_apply)

    status_parser = subparsers.add_parser("status", help="Show catalog completion")
    status_parser.add_argument("--lang", required=True, choices=LANGUAGES)
    status_parser.add_argument("--show-missing", type=int, default=5)
    status_parser.set_defaults(func=cmd_status)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
