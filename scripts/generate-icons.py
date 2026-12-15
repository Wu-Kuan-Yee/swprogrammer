#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate every platform icon asset for SWProgrammer from appicon.svg.

The vector master lives at resources/icons/appicon.svg. This script rasterizes
it with rsvg-convert (or Inkscape / ImageMagick as fallbacks), normalizes every
PNG through Pillow so that metadata is stripped and output is deterministic,
and composes the platform bundles:

  * desktop PNGs (appicon.png, appicon-16.png ... appicon-1024.png, plus the
    192 and 384 px PWA extras)
  * Windows ICO (16-256; 32-bit BMP entries, PNG for 256)
  * macOS ICNS (16-1024 @1x/2x; canonical ARGB RLE chunks for 16/32 px, PNG
    chunks for the rest, plus TOC; accepted by macOS `iconutil` and `sips`)
  * Linux hicolor PNGs (linux/swprogrammer-16.png ... -512.png)
  * Android legacy, round and adaptive-foreground mipmaps + XML resources
  * iOS AppIcon.appiconset (opaque PNGs + Contents.json)
  * HarmonyOS icon and layered-foreground PNGs

Usage:
    python3 scripts/generate-icons.py            # write resources/icons/**
    python3 scripts/generate-icons.py --check    # re-render to a temp dir and
                                                 # fail if checked-in files drift
    python3 scripts/generate-icons.py --verbose  # list every file written

Requirements:
    Python 3.9+, Pillow, and one SVG rasterizer on PATH:
    rsvg-convert (preferred), Inkscape, or ImageMagick (magick / convert).
    iconutil is not required: the ICNS container is written directly in the
    same layout Apple's iconutil emits and is accepted by macOS `iconutil`
    and `sips`.

No timestamps, host names, or other environment metadata are written into any
output. PNGs are re-encoded by Pillow from pixel data only, so text/EXIF/time
chunks cannot survive rasterization.
"""

from __future__ import annotations

import argparse
import io
import json
import shutil
import struct
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

try:
    from PIL import Image, ImageDraw
except ImportError:  # pragma: no cover - environment guard
    sys.exit("error: Pillow is required (pip install Pillow)")

REPO_ROOT = Path(__file__).resolve().parent.parent
ICON_DIR = REPO_ROOT / "resources" / "icons"
MASTER_SVG = ICON_DIR / "appicon.svg"

SVG_NS = "http://www.w3.org/2000/svg"
ET.register_namespace("", SVG_NS)

# Palette used by the artwork (kept here for the Android background XML and
# for validation). Keep in sync with resources/icons/appicon.svg.
TILE_BASE = "#101823"

# 192 and 384 are emitted for PWA manifests in addition to the standard
# desktop sizes; appicon.png is the 512 px runtime window icon.
DESKTOP_SIZES = (16, 24, 32, 48, 64, 128, 192, 256, 384, 512, 1024)
LINUX_SIZES = (16, 24, 32, 48, 64, 128, 256, 512)
ICO_SIZES = (16, 24, 32, 48, 64, 128, 256)
ICO_PNG_MIN_SIZE = 256

# ICNS chunk type -> (pixel size, encoding). ic04/ic05 are the 16 and 32 px
# @1x slots in Apple's RLE-compressed ARGB format; ic07..ic10 are 128/256/512/
# 1024 @1x PNG; ic11..ic14 are the @2x PNG slots (16@2x, 32@2x, 128@2x,
# 256@2x). This is the same set of chunks iconutil writes on macOS.
ICNS_LAYOUT = (
    (b"ic04", 16, "argb"),
    (b"ic05", 32, "argb"),
    (b"ic07", 128, "png"),
    (b"ic08", 256, "png"),
    (b"ic09", 512, "png"),
    (b"ic10", 1024, "png"),
    (b"ic11", 32, "png"),   # 16x16@2x
    (b"ic12", 64, "png"),   # 32x32@2x
    (b"ic13", 256, "png"),  # 128x128@2x
    (b"ic14", 512, "png"),  # 256x256@2x
)

# (idiom, point size, scale, pixel size). Pixel sizes are shared between
# entries, so the appiconset contains one file per distinct pixel size.
IOS_ENTRIES = (
    ("iphone", "20x20", "2x", 40),
    ("iphone", "20x20", "3x", 60),
    ("iphone", "29x29", "2x", 58),
    ("iphone", "29x29", "3x", 87),
    ("iphone", "40x40", "2x", 80),
    ("iphone", "40x40", "3x", 120),
    ("iphone", "60x60", "2x", 120),
    ("iphone", "60x60", "3x", 180),
    ("ipad", "20x20", "1x", 20),
    ("ipad", "20x20", "2x", 40),
    ("ipad", "29x29", "1x", 29),
    ("ipad", "29x29", "2x", 58),
    ("ipad", "40x40", "1x", 40),
    ("ipad", "40x40", "2x", 80),
    ("ipad", "76x76", "1x", 76),
    ("ipad", "76x76", "2x", 152),
    ("ipad", "83.5x83.5", "2x", 167),
    ("ios-marketing", "1024x1024", "1x", 1024),
)

# (mipmap directory, legacy icon px, adaptive foreground px) at 1x..4x.
ANDROID_DENSITIES = (
    ("mdpi", 48, 108),
    ("hdpi", 72, 162),
    ("xhdpi", 96, 216),
    ("xxhdpi", 144, 324),
    ("xxxhdpi", 192, 432),
)
ANDROID_BACKGROUND = TILE_BASE
ANDROID_ADAPTIVE_XML = """<?xml version="1.0" encoding="utf-8"?>
<!-- SPDX-License-Identifier: MIT -->
<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">
  <background android:drawable="@color/ic_launcher_background"/>
  <foreground android:drawable="@mipmap/ic_launcher_foreground"/>
</adaptive-icon>
"""
ANDROID_BACKGROUND_XML = f"""<?xml version="1.0" encoding="utf-8"?>
<!-- SPDX-License-Identifier: MIT -->
<resources>
  <color name="ic_launcher_background">{ANDROID_BACKGROUND}</color>
</resources>
"""

# The adaptive foreground must stay inside the 66 dp safe-zone circle of the
# 108 dp adaptive canvas. The mark's furthest point is ~319 units from the
# centre of the 1024 master; scaling by 0.96 puts it at ~32.3 dp at mdpi.
FOREGROUND_SAFE_SCALE = 0.96

HARMONY_ICON_SIZE = 512
HARMONY_FOREGROUND_SIZE = 1024

FORBIDDEN_PNG_CHUNKS = {b"tEXt", b"zTXt", b"iTXt", b"tIME", b"eXIf"}
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"

# Static files in resources/icons that are not generated.
STATIC_FILES = {"README.md", "appicon.svg"}


class GenerationError(RuntimeError):
    """Raised when an input, tool, or output does not meet expectations."""


# ---------------------------------------------------------------------------
# SVG rasterization
# ---------------------------------------------------------------------------


class Rasterizer:
    """Rasterizes an SVG at an exact pixel size using the first available tool."""

    def __init__(self) -> None:
        self.tool: str | None = None
        for name in ("rsvg-convert", "inkscape", "magick", "convert"):
            exe = shutil.which(name)
            if exe:
                self.tool = name
                self.exe = exe
                break
        if self.tool is None:
            raise GenerationError(
                "no SVG rasterizer found; install librsvg (rsvg-convert), Inkscape, or ImageMagick"
            )

    def render(self, svg: Path, size: int, destination: Path) -> None:
        if self.tool == "rsvg-convert":
            args = [self.exe, "-w", str(size), "-h", str(size), "-o", str(destination), str(svg)]
        elif self.tool == "inkscape":
            args = [
                self.exe,
                "--export-type=png",
                f"--export-filename={destination}",
                f"--export-width={size}",
                f"--export-height={size}",
                str(svg),
            ]
        else:  # ImageMagick; render at 2x density, then force the exact size.
            args = [
                self.exe,
                "-background",
                "none",
                "-density",
                "192",
                str(svg),
                "-resize",
                f"{size}x{size}!",
                str(destination),
            ]
        result = subprocess.run(args, capture_output=True, text=True)
        if result.returncode != 0 or not destination.exists():
            detail = (result.stderr or result.stdout).strip()
            raise GenerationError(
                f"{self.tool} failed to render {svg.name} at {size}px: {detail}"
            )


def build_variant_svgs(work: Path) -> dict[str, Path]:
    """Derive the full-bleed and adaptive-foreground SVGs from appicon.svg.

    The master SVG keeps the artwork in #artwork, the tile in #tile and the
    mark in #mark. Editing those groups keeps appicon.svg the single source of
    truth for every output.
    """
    if not MASTER_SVG.exists():
        raise GenerationError(f"missing vector master: {MASTER_SVG.relative_to(REPO_ROOT)}")

    def load() -> tuple[ET.ElementTree, ET.Element, dict[ET.Element, ET.Element]]:
        tree = ET.parse(MASTER_SVG)
        root = tree.getroot()
        parents = {child: parent for parent in root.iter() for child in parent}
        return tree, root, parents

    def by_id(root: ET.Element, element_id: str) -> ET.Element:
        for element in root.iter():
            if element.get("id") == element_id:
                return element
        raise GenerationError(f"appicon.svg is missing the #{element_id} element")

    variants = {"desktop": MASTER_SVG}

    # Full-bleed square: no desktop margin, square tile corners, no rim. Used
    # for iOS, Android legacy/round icons and the HarmonyOS icon; the platform
    # applies its own mask.
    tree, root, parents = load()
    by_id(root, "artwork").set("transform", "translate(0 0) scale(1)")
    by_id(root, "tile-base").set("rx", "0")
    rim = by_id(root, "tile-rim")
    parents[rim].remove(rim)
    fullbleed = work / "appicon-fullbleed.svg"
    tree.write(fullbleed, encoding="utf-8", xml_declaration=True)
    variants["fullbleed"] = fullbleed

    # Adaptive foreground: mark only on a transparent canvas, scaled into the
    # Android adaptive-icon safe zone. The background layer is solid #101823.
    tree, root, parents = load()
    by_id(root, "artwork").set("transform", "translate(0 0) scale(1)")
    tile = by_id(root, "tile")
    parents[tile].remove(tile)
    mark = by_id(root, "mark")
    mark.set(
        "transform",
        f"translate(512 512) scale({FOREGROUND_SAFE_SCALE:g}) translate(-512 -512)",
    )
    foreground = work / "appicon-foreground.svg"
    tree.write(foreground, encoding="utf-8", xml_declaration=True)
    variants["foreground"] = foreground

    return variants


# ---------------------------------------------------------------------------
# Image helpers
# ---------------------------------------------------------------------------


def load_render(rasterizer: Rasterizer, svg: Path, size: int, work: Path) -> Image.Image:
    raw = work / f"render-{svg.stem}-{size}.png"
    rasterizer.render(svg, size, raw)
    with Image.open(raw) as image:
        image.load()
        if image.size != (size, size):
            raise GenerationError(f"expected {size}x{size} render, got {image.size}")
        return image.convert("RGBA")


def flatten(image: Image.Image, colour: str = TILE_BASE) -> Image.Image:
    """Composite an image over an opaque background and return RGB."""
    background = Image.new("RGBA", image.size, colour)
    return Image.alpha_composite(background, image.convert("RGBA")).convert("RGB")


def save_png(image: Image.Image, path: Path, *, opaque: bool = False) -> bytes:
    """Write a deterministic, metadata-free PNG and return its bytes."""
    path.parent.mkdir(parents=True, exist_ok=True)
    image = image.convert("RGB" if opaque else "RGBA")
    image.info.clear()
    buffer = io.BytesIO()
    image.save(buffer, format="PNG", optimize=True)
    data = buffer.getvalue()
    path.write_bytes(data)
    return data


def png_bytes(image: Image.Image, *, opaque: bool = False) -> bytes:
    image = image.convert("RGB" if opaque else "RGBA")
    image.info.clear()
    buffer = io.BytesIO()
    image.save(buffer, format="PNG", optimize=True)
    return buffer.getvalue()


def round_icon(image: Image.Image, supersample: int = 8) -> Image.Image:
    """Apply an alpha circular mask to a square icon (Android round variant)."""
    width, height = image.size
    big = supersample
    mask_hi = Image.new("L", (width * big, height * big), 0)
    ImageDraw.Draw(mask_hi).ellipse((0, 0, width * big - 1, height * big - 1), fill=255)
    mask = mask_hi.resize((width, height), Image.Resampling.LANCZOS)
    result = image.convert("RGBA")
    result.putalpha(mask)
    return result


# ---------------------------------------------------------------------------
# Windows ICO
# ---------------------------------------------------------------------------


def _dib_entry(image: Image.Image) -> bytes:
    """Return a 32-bit bottom-up DIB (BITMAPINFOHEADER + BGRA + AND mask)."""
    rgba = image.convert("RGBA")
    width, height = rgba.size
    red, green, blue, alpha = rgba.split()
    bgra = Image.merge("RGBA", (blue, green, red, alpha))
    pixels = bgra.transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes()

    mask_stride = ((width + 31) // 32) * 4
    alpha_rows = alpha.transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes()
    mask = bytearray(mask_stride * height)
    for y in range(height):
        row_start = y * mask_stride
        for x in range(width):
            if alpha_rows[y * width + x] < 128:
                mask[row_start + x // 8] |= 0x80 >> (x % 8)

    header = struct.pack(
        "<IiiHHIIiiII",
        40,                    # biSize
        width,                 # biWidth
        height * 2,            # biHeight (colour + AND mask)
        1,                     # biPlanes
        32,                    # biBitCount
        0,                     # biCompression (BI_RGB)
        len(pixels) + len(mask),
        0,                     # biXPelsPerMeter
        0,                     # biYPelsPerMeter
        0,                     # biClrUsed
        0,                     # biClrImportant
    )
    return header + pixels + bytes(mask)


def ico_bytes(images: dict[int, Image.Image]) -> bytes:
    """Build a multi-size ICO: 32-bit BMP entries for small sizes, PNG for 256."""
    entries: list[tuple[int, bytes]] = []
    for size in sorted(images):
        if size >= ICO_PNG_MIN_SIZE:
            data = png_bytes(images[size])
        else:
            data = _dib_entry(images[size])
        entries.append((size, data))

    directory = bytearray()
    offset = 6 + 16 * len(entries)
    for size, data in entries:
        width = 0 if size >= 256 else size
        directory += struct.pack(
            "<BBBBHHII",
            width,               # bWidth (0 means 256)
            width,               # bHeight
            0,                   # bColorCount
            0,                   # bReserved
            1,                   # wPlanes
            32,                  # wBitCount
            len(data),           # dwBytesInRes
            offset,              # dwImageOffset
        )
        offset += len(data)

    header = struct.pack("<HHH", 0, 1, len(entries))
    return bytes(header) + bytes(directory) + b"".join(data for _, data in entries)


# ---------------------------------------------------------------------------
# macOS ICNS
# ---------------------------------------------------------------------------


def _rle_channel(values: bytes) -> bytes:
    """PackBits-style RLE used inside Apple's 32-bit ARGB icon chunks.

    A control byte below 0x80 starts a literal run of (byte + 1) bytes; a
    control byte with the high bit set repeats the following byte
    ((byte & 0x7f) + 3) times.
    """
    out = bytearray()
    index = 0
    total = len(values)
    while index < total:
        end = index + 1
        while end < total and values[end] == values[index] and end - index < 130:
            end += 1
        run = end - index
        if run >= 3:
            out.append(0x80 | (run - 3))
            out.append(values[index])
            index = end
            continue
        start = index
        index += 1
        while index < total and index - start < 128:
            if index + 2 < total and values[index] == values[index + 1] == values[index + 2]:
                break
            index += 1
        out.append(index - start - 1)
        out += values[start:index]
    return bytes(out)


def argb_rle(image: Image.Image) -> bytes:
    """Encode an icon as Apple's 'ARGB' RLE payload (alpha, red, green, blue)."""
    rgba = image.convert("RGBA")
    red, green, blue, alpha = rgba.split()
    return b"ARGB" + b"".join(
        _rle_channel(channel)
        for channel in (alpha.tobytes(), red.tobytes(), green.tobytes(), blue.tobytes())
    )


def decode_argb_rle(payload: bytes, size: int) -> Image.Image:
    """Decode an Apple 'ARGB' RLE payload back to an RGBA image (validation)."""
    if payload[:4] != b"ARGB":
        raise GenerationError("ICNS ARGB chunk is missing its magic")
    data = payload[4:]
    position = 0
    channels: list[bytes] = []
    needed = size * size
    for _ in range(4):
        out = bytearray()
        while len(out) < needed:
            if position >= len(data):
                raise GenerationError("ICNS ARGB chunk is truncated")
            control = data[position]
            position += 1
            if control & 0x80:
                count = (control & 0x7F) + 3
                if position >= len(data):
                    raise GenerationError("ICNS ARGB run value is truncated")
                out += bytes([data[position]]) * count
                position += 1
            else:
                count = control + 1
                out += data[position : position + count]
                position += count
        if len(out) != needed:
            raise GenerationError("ICNS ARGB channel has the wrong length")
        channels.append(bytes(out))
    alpha, red, green, blue = channels
    return Image.merge(
        "RGBA",
        (
            Image.frombytes("L", (size, size), red),
            Image.frombytes("L", (size, size), green),
            Image.frombytes("L", (size, size), blue),
            Image.frombytes("L", (size, size), alpha),
        ),
    )


def icns_bytes(images: dict[int, Image.Image], pngs: dict[int, bytes]) -> bytes:
    """Build a modern ICNS container (ARGB for 16/32, PNG for the rest) + TOC."""
    chunks: list[tuple[bytes, int, bytes]] = []
    for chunk_type, size, encoding in ICNS_LAYOUT:
        data = argb_rle(images[size]) if encoding == "argb" else pngs[size]
        chunks.append((chunk_type, 8 + len(data), data))

    toc_body = b"".join(chunk_type + struct.pack(">I", length) for chunk_type, length, _ in chunks)
    toc_length = 8 + len(toc_body)
    total = 8 + toc_length + sum(length for _, length, _ in chunks)

    out = bytearray(b"icns" + struct.pack(">I", total))
    out += b"TOC " + struct.pack(">I", toc_length) + toc_body
    for chunk_type, length, data in chunks:
        out += chunk_type + struct.pack(">I", length) + data
    return bytes(out)


# ---------------------------------------------------------------------------
# iOS / Android metadata
# ---------------------------------------------------------------------------


def ios_contents_json() -> str:
    images = [
        {
            "filename": f"AppIcon-{pixels}.png",
            "idiom": idiom,
            "scale": scale,
            "size": point_size,
        }
        for idiom, point_size, scale, pixels in IOS_ENTRIES
    ]
    document = {"images": images, "info": {"author": "xcode", "version": 1}}
    return json.dumps(document, indent=2, ensure_ascii=True) + "\n"


def expected_ios_files() -> list[str]:
    return [f"AppIcon-{pixels}.png" for pixels in sorted({e[3] for e in IOS_ENTRIES})]


ANDROID_ADAPTIVE_FILES = (
    "android/mipmap-anydpi-v26/ic_launcher.xml",
    "android/mipmap-anydpi-v26/ic_launcher_round.xml",
    "android/values/ic_launcher_background.xml",
)


def expected_constant_files() -> list[str]:
    """Non-PNG generated files."""
    return ["ios/AppIcon.appiconset/Contents.json", *ANDROID_ADAPTIVE_FILES]


# ---------------------------------------------------------------------------
# Generation
# ---------------------------------------------------------------------------


def generate_all(destination: Path, work: Path, verbose: bool = False) -> list[str]:
    """Generate every icon asset below `destination`; return relative paths."""
    rasterizer = Rasterizer()
    variants = build_variant_svgs(work)
    renders: dict[tuple[str, int], Image.Image] = {}

    def render(variant: str, size: int) -> Image.Image:
        key = (variant, size)
        if key not in renders:
            renders[key] = load_render(rasterizer, variants[variant], size, work)
        return renders[key]

    written: list[str] = []

    def emit(relative: str, image: Image.Image, *, opaque: bool = False) -> None:
        save_png(image, destination / relative, opaque=opaque)
        written.append(relative)

    def emit_bytes(relative: str, data: bytes) -> None:
        path = destination / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        written.append(relative)

    def emit_text(relative: str, text: str) -> None:
        path = destination / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(text.encode("utf-8"))
        written.append(relative)

    # --- Desktop PNGs and runtime window icon -----------------------------
    desktop_pngs: dict[int, bytes] = {}
    for size in DESKTOP_SIZES:
        image = render("desktop", size)
        if size == 512:
            # appicon-512.png and appicon.png are the same asset; save once.
            data = save_png(image, destination / f"appicon-{size}.png")
            written.append(f"appicon-{size}.png")
            (destination / "appicon.png").write_bytes(data)
            written.append("appicon.png")
        else:
            data = save_png(image, destination / f"appicon-{size}.png")
            written.append(f"appicon-{size}.png")
        desktop_pngs[size] = data

    # --- Linux hicolor theme ----------------------------------------------
    for size in LINUX_SIZES:
        emit(f"linux/swprogrammer-{size}.png", render("desktop", size))

    # --- Windows ICO -------------------------------------------------------
    ico_sources = {size: render("desktop", size) for size in ICO_SIZES}
    emit_bytes("appicon.ico", ico_bytes(ico_sources))

    # --- macOS ICNS --------------------------------------------------------
    icns_images = {size: render("desktop", size) for size in (16, 32)}
    emit_bytes("appicon.icns", icns_bytes(icns_images, desktop_pngs))

    # --- Android -----------------------------------------------------------
    for density, legacy_size, foreground_size in ANDROID_DENSITIES:
        legacy = flatten(render("fullbleed", legacy_size))
        emit(f"android/mipmap-{density}/ic_launcher.png", legacy, opaque=True)
        emit(
            f"android/mipmap-{density}/ic_launcher_round.png",
            round_icon(render("fullbleed", legacy_size)),
        )
        emit(
            f"android/mipmap-{density}/ic_launcher_foreground.png",
            render("foreground", foreground_size),
        )
    for relative in ANDROID_ADAPTIVE_FILES:
        if relative.endswith("ic_launcher_background.xml"):
            emit_text(relative, ANDROID_BACKGROUND_XML)
        else:
            emit_text(relative, ANDROID_ADAPTIVE_XML)

    # --- iOS ---------------------------------------------------------------
    ios_dir = "ios/AppIcon.appiconset"
    for pixels in sorted({entry[3] for entry in IOS_ENTRIES}):
        icon = flatten(render("fullbleed", pixels))
        emit(f"{ios_dir}/AppIcon-{pixels}.png", icon, opaque=True)
    emit_text(f"{ios_dir}/Contents.json", ios_contents_json())

    # --- HarmonyOS ---------------------------------------------------------
    emit(
        "harmony/icon.png",
        flatten(render("fullbleed", HARMONY_ICON_SIZE)),
        opaque=True,
    )
    emit(
        "harmony/icon_foreground.png",
        render("foreground", HARMONY_FOREGROUND_SIZE),
    )

    if verbose:
        for relative in written:
            print(f"  wrote {relative}")
    return written


# ---------------------------------------------------------------------------
# Validation
# ---------------------------------------------------------------------------


def png_chunks(data: bytes) -> list[bytes]:
    """Return the chunk types in a PNG byte string (excluding signature)."""
    if data[:8] != PNG_SIGNATURE:
        raise GenerationError("not a PNG")
    chunks: list[bytes] = []
    offset = 8
    while offset + 8 <= len(data):
        length = struct.unpack(">I", data[offset : offset + 4])[0]
        chunk_type = data[offset + 4 : offset + 8]
        chunks.append(chunk_type)
        offset += 12 + length
        if chunk_type == b"IEND":
            break
    return chunks


def _check_png(path: Path, expected_size: tuple[int, int], expected_mode: str) -> Image.Image:
    data = path.read_bytes()
    if data[:8] != PNG_SIGNATURE:
        raise GenerationError(f"{path}: not a PNG")
    forbidden = [c for c in png_chunks(data) if c in FORBIDDEN_PNG_CHUNKS]
    if forbidden:
        names = ", ".join(c.decode("ascii") for c in forbidden)
        raise GenerationError(f"{path}: contains metadata chunks ({names})")
    with Image.open(io.BytesIO(data)) as image:
        image.load()
        if image.size != expected_size:
            raise GenerationError(f"{path}: expected {expected_size}, got {image.size}")
        if image.mode != expected_mode:
            raise GenerationError(f"{path}: expected mode {expected_mode}, got {image.mode}")
        return image.copy()


def validate_all(root: Path) -> None:
    """Check sizes, colour modes, container structure, and metadata hygiene."""
    for size in DESKTOP_SIZES:
        image = _check_png(root / f"appicon-{size}.png", (size, size), "RGBA")
        if image.getpixel((0, 0))[3] != 0:
            raise GenerationError(f"appicon-{size}.png: outer corner should be transparent")
        if image.getpixel((size // 2, size // 2))[3] != 255:
            raise GenerationError(f"appicon-{size}.png: centre should be opaque")
    runtime = _check_png(root / "appicon.png", (512, 512), "RGBA")
    if runtime.tobytes() != _check_png(root / "appicon-512.png", (512, 512), "RGBA").tobytes():
        raise GenerationError("appicon.png differs from appicon-512.png")
    desktop_bytes = {
        size: (root / f"appicon-{size}.png").read_bytes() for size in DESKTOP_SIZES
    }

    for size in LINUX_SIZES:
        _check_png(root / f"linux/swprogrammer-{size}.png", (size, size), "RGBA")

    # ICO: header, directory, 32-bit DIBs for small sizes, PNG for 256.
    ico = (root / "appicon.ico").read_bytes()
    reserved, kind, count = struct.unpack("<HHH", ico[:6])
    if (reserved, kind) != (0, 1) or count != len(ICO_SIZES):
        raise GenerationError("appicon.ico: invalid ICONDIR header")
    found_sizes: list[int] = []
    for index in range(count):
        base = 6 + index * 16
        width, height, _, _, planes, bits, length, offset = struct.unpack(
            "<BBBBHHII", ico[base : base + 16]
        )
        size = 256 if width == 0 else width
        if height != width or planes != 1 or bits != 32:
            raise GenerationError(f"appicon.ico: bad directory entry for {size}px")
        payload = ico[offset : offset + length]
        if len(payload) != length:
            raise GenerationError(f"appicon.ico: truncated payload for {size}px")
        if size >= ICO_PNG_MIN_SIZE:
            if payload[:8] != PNG_SIGNATURE:
                raise GenerationError("appicon.ico: 256px entry is not PNG")
            with Image.open(io.BytesIO(payload)) as image:
                if image.size != (size, size):
                    raise GenerationError("appicon.ico: 256px PNG has wrong size")
        else:
            dib_size, dib_w, dib_h = struct.unpack("<Iii", payload[:12])
            if dib_size != 40 or dib_w != size or dib_h != size * 2:
                raise GenerationError(f"appicon.ico: bad DIB header for {size}px")
            expected_len = 40 + size * size * 4 + ((size + 31) // 32) * 4 * size
            if len(payload) != expected_len:
                raise GenerationError(f"appicon.ico: bad DIB payload size for {size}px")
        found_sizes.append(size)
    if sorted(found_sizes) != sorted(ICO_SIZES):
        raise GenerationError(f"appicon.ico: sizes {found_sizes} != {list(ICO_SIZES)}")

    # ICNS: header, TOC, chunks, and embedded PNG dimensions.
    icns = (root / "appicon.icns").read_bytes()
    if icns[:4] != b"icns":
        raise GenerationError("appicon.icns: bad magic")
    declared = struct.unpack(">I", icns[4:8])[0]
    if declared != len(icns):
        raise GenerationError("appicon.icns: declared length does not match file size")
    if icns[8:12] != b"TOC ":
        raise GenerationError("appicon.icns: missing TOC chunk")
    toc_len = struct.unpack(">I", icns[12:16])[0]
    toc_entries: dict[bytes, int] = {}
    toc_offset = 16
    toc_end = 8 + toc_len
    while toc_offset + 8 <= toc_end:
        toc_entries[icns[toc_offset : toc_offset + 4]] = struct.unpack(
            ">I", icns[toc_offset + 4 : toc_offset + 8]
        )[0]
        toc_offset += 8
    if toc_offset != toc_end:
        raise GenerationError("appicon.icns: malformed TOC chunk")
    if set(toc_entries) != {chunk_type for chunk_type, _, _ in ICNS_LAYOUT}:
        raise GenerationError("appicon.icns: TOC entries do not match chunk layout")
    chunks: dict[bytes, bytes] = {}
    offset = 8 + toc_len
    while offset < len(icns):
        chunk_type = icns[offset : offset + 4]
        length = struct.unpack(">I", icns[offset + 4 : offset + 8])[0]
        chunks[chunk_type] = icns[offset + 8 : offset + length]
        offset += length
    for chunk_type, size, encoding in ICNS_LAYOUT:
        if chunk_type not in chunks:
            raise GenerationError(f"appicon.icns: missing {chunk_type!r} chunk")
        payload = chunks[chunk_type]
        if toc_entries.get(chunk_type) != 8 + len(payload):
            raise GenerationError(f"appicon.icns: TOC length mismatch for {chunk_type!r}")
        if encoding == "argb":
            decoded = decode_argb_rle(payload, size)
            source = Image.open(root / f"appicon-{size}.png").convert("RGBA")
            if decoded.tobytes() != source.tobytes():
                raise GenerationError(f"appicon.icns: {chunk_type!r} ARGB payload differs from source")
        else:
            if payload != desktop_bytes[size]:
                raise GenerationError(
                    f"appicon.icns: {chunk_type!r} PNG payload differs from appicon-{size}.png"
                )
    if set(chunks) != {chunk_type for chunk_type, _, _ in ICNS_LAYOUT}:
        raise GenerationError("appicon.icns: unexpected chunk set")

    # Android.
    for density, legacy_size, foreground_size in ANDROID_DENSITIES:
        base = root / f"android/mipmap-{density}"
        legacy = _check_png(base / "ic_launcher.png", (legacy_size, legacy_size), "RGB")
        if legacy.getpixel((0, 0)) != (16, 24, 35):
            raise GenerationError(f"{base}/ic_launcher.png: expected full-bleed tile colour")
        round_img = _check_png(
            base / "ic_launcher_round.png", (legacy_size, legacy_size), "RGBA"
        )
        if round_img.getpixel((0, 0))[3] != 0:
            raise GenerationError(f"{base}/ic_launcher_round.png: corner should be transparent")
        if round_img.getpixel((legacy_size // 2, legacy_size // 2))[3] != 255:
            raise GenerationError(f"{base}/ic_launcher_round.png: centre should be opaque")
        foreground = _check_png(
            base / "ic_launcher_foreground.png",
            (foreground_size, foreground_size),
            "RGBA",
        )
        if foreground.getpixel((0, 0))[3] != 0:
            raise GenerationError(f"{base}/ic_launcher_foreground.png: corner should be transparent")
        # The mark must fit the 66 dp safe circle: every opaque pixel lies
        # within 33 dp of the centre (measured in 108 dp units).
        alpha = foreground.getchannel("A")
        if alpha.getbbox() is None:
            raise GenerationError(f"{base}/ic_launcher_foreground.png: empty foreground")
        width = foreground_size
        radius = width * 33.0 / 108.0
        centre = width / 2.0
        pixels = alpha.tobytes()
        max_distance = 0.0
        for y in range(width):
            row = pixels[y * width : (y + 1) * width]
            for x, value in enumerate(row):
                if value:
                    distance = ((x + 0.5 - centre) ** 2 + (y + 0.5 - centre) ** 2) ** 0.5
                    if distance > max_distance:
                        max_distance = distance
        if max_distance > radius + 0.75:
            raise GenerationError(
                f"{base}/ic_launcher_foreground.png: content reaches {max_distance:.1f}px "
                f"from centre, outside the 33 dp safe radius ({radius:.1f}px)"
            )
    if ANDROID_BACKGROUND not in (root / "android/values/ic_launcher_background.xml").read_text():
        raise GenerationError("android/values/ic_launcher_background.xml: colour missing")
    for relative in ANDROID_ADAPTIVE_FILES[:2]:
        text = (root / relative).read_text()
        if "ic_launcher_foreground" not in text or "ic_launcher_background" not in text:
            raise GenerationError(f"{relative}: adaptive-icon wiring missing")

    # iOS: every Contents.json entry resolves to an opaque RGB PNG of the
    # expected size, and no stray images exist.
    ios_dir = root / "ios/AppIcon.appiconset"
    contents = json.loads((ios_dir / "Contents.json").read_text())
    if contents.get("info") != {"author": "xcode", "version": 1}:
        raise GenerationError("ios/AppIcon.appiconset/Contents.json: unexpected info block")
    if len(contents.get("images", [])) != len(IOS_ENTRIES):
        raise GenerationError("ios/AppIcon.appiconset/Contents.json: wrong image count")
    referenced = set()
    entries_by_key = {(idiom, size, scale): pixels for idiom, size, scale, pixels in IOS_ENTRIES}
    for entry in contents["images"]:
        key = (entry["idiom"], entry["size"], entry["scale"])
        if key not in entries_by_key:
            raise GenerationError(f"Contents.json: unexpected entry {key}")
        pixels = entries_by_key[key]
        filename = entry["filename"]
        if filename != f"AppIcon-{pixels}.png":
            raise GenerationError(f"Contents.json: {key} points at {filename}")
        referenced.add(filename)
        _check_png(ios_dir / filename, (pixels, pixels), "RGB")
    expected_files = set(expected_ios_files())
    actual_files = {p.name for p in ios_dir.glob("*.png")}
    if actual_files != expected_files or referenced != expected_files:
        raise GenerationError("ios/AppIcon.appiconset: file set does not match Contents.json")

    # HarmonyOS.
    _check_png(root / "harmony/icon.png", (HARMONY_ICON_SIZE, HARMONY_ICON_SIZE), "RGB")
    harmony_fg = _check_png(
        root / "harmony/icon_foreground.png",
        (HARMONY_FOREGROUND_SIZE, HARMONY_FOREGROUND_SIZE),
        "RGBA",
    )
    if harmony_fg.getpixel((0, 0))[3] != 0:
        raise GenerationError("harmony/icon_foreground.png: corner should be transparent")


# ---------------------------------------------------------------------------
# Drift check
# ---------------------------------------------------------------------------


def expected_generated_files() -> set[str]:
    files = {f"appicon-{size}.png" for size in DESKTOP_SIZES}
    files.add("appicon.png")
    files.add("appicon.ico")
    files.add("appicon.icns")
    files.update(f"linux/swprogrammer-{size}.png" for size in LINUX_SIZES)
    for density, _, _ in ANDROID_DENSITIES:
        files.update(
            {
                f"android/mipmap-{density}/ic_launcher.png",
                f"android/mipmap-{density}/ic_launcher_round.png",
                f"android/mipmap-{density}/ic_launcher_foreground.png",
            }
        )
    files.update(ANDROID_ADAPTIVE_FILES)
    files.update(f"ios/AppIcon.appiconset/{name}" for name in expected_ios_files())
    files.add("ios/AppIcon.appiconset/Contents.json")
    files.add("harmony/icon.png")
    files.add("harmony/icon_foreground.png")
    return files


def check_drift(verbose: bool = False) -> int:
    expected = expected_generated_files()
    with tempfile.TemporaryDirectory(prefix="swp-icons-") as temp:
        work = Path(temp) / "work"
        generated = Path(temp) / "generated"
        work.mkdir()
        generated.mkdir()
        written = set(generate_all(generated, work, verbose=verbose))
        if written != expected:
            print("error: generator output set does not match expected file list", file=sys.stderr)
            print(f"  missing: {sorted(expected - written)}", file=sys.stderr)
            print(f"  unexpected: {sorted(written - expected)}", file=sys.stderr)
            return 1
        validate_all(generated)

        mismatches: list[str] = []
        missing: list[str] = []
        for relative in sorted(expected):
            committed = ICON_DIR / relative
            if not committed.exists():
                missing.append(relative)
                continue
            if committed.read_bytes() != (generated / relative).read_bytes():
                mismatches.append(relative)

        present = {
            path.relative_to(ICON_DIR).as_posix()
            for path in ICON_DIR.rglob("*")
            if path.is_file()
        }
        extras = sorted(present - expected - STATIC_FILES)

        if missing:
            print("missing files:", file=sys.stderr)
            for relative in missing:
                print(f"  {relative}", file=sys.stderr)
        if mismatches:
            print("files differ from a fresh generation:", file=sys.stderr)
            for relative in mismatches:
                print(f"  {relative}", file=sys.stderr)
        if extras:
            print("unexpected files in resources/icons:", file=sys.stderr)
            for relative in extras:
                print(f"  {relative}", file=sys.stderr)
        if missing or mismatches or extras:
            return 1
        print(f"OK: {len(expected)} generated icon files match a fresh render")
        return 0


# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Generate SWProgrammer platform icons from resources/icons/appicon.svg"
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="render to a temporary directory and verify checked-in assets match",
    )
    parser.add_argument("--verbose", action="store_true", help="list each generated file")
    args = parser.parse_args(argv)

    try:
        if args.check:
            return check_drift(verbose=args.verbose)

        with tempfile.TemporaryDirectory(prefix="swp-icons-") as temp:
            work = Path(temp)
            written = generate_all(ICON_DIR, work, verbose=args.verbose)
        validate_all(ICON_DIR)
        print(
            f"Generated {len(written)} icon files under "
            f"{ICON_DIR.relative_to(REPO_ROOT)}/ (validated)"
        )
        return 0
    except GenerationError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
