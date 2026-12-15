#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
#
# Regenerate the documentation screenshots with the offscreen capture harness.
# Desktop screenshots use the offscreen software renderer for exact 1440x900
# dimensions. Compact screenshots prefer the native renderer (when a display is
# available) because QtQuick.Shapes clipping can differ under the offscreen
# software backend; native Retina captures are downscaled to logical pixels.
#
# Usage:
#   tools/capture-screenshots.sh [capture-binary] [output-directory]
# Environment:
#   SWP_CAPTURE_OFFSCREEN=1  force offscreen rendering for compact screenshots

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

BIN="${1:-build/release/src/swprogrammer-capture}"
OUT="${2:-docs/screenshots}"
FW="examples/firmware"

if [ ! -x "$BIN" ]; then
    echo "error: capture binary not found or not executable: $BIN" >&2
    echo "Build it first: cmake --build build/release --target swprogrammer-capture" >&2
    exit 2
fi

mkdir -p "$OUT"

offscreen() {
    QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software "$BIN" "$@"
}

native() {
    env -u QT_QPA_PLATFORM -u QT_QUICK_BACKEND "$BIN" "$@"
}

use_native_compact=1
if [ "${SWP_CAPTURE_OFFSCREEN:-0}" = "1" ]; then
    use_native_compact=0
fi
if [ "$(uname -s)" != "Darwin" ] && [ -z "${DISPLAY:-}" ] && [ -z "${WAYLAND_DISPLAY:-}" ]; then
    use_native_compact=0
fi

capture_compact() {
    local out_file="$1"
    shift
    if [ "$use_native_compact" = "1" ]; then
        native "$@" --out "$out_file"
        # Downscale Retina captures (2x) to logical pixels when Pillow is available.
        python3 - "$out_file" <<'PY'
import sys
from pathlib import Path
try:
    from PIL import Image
except Exception:
    sys.exit(0)
path = Path(sys.argv[1])
image = Image.open(path)
if image.width % 2 == 0 and image.height % 2 == 0:
    image = image.resize((image.width // 2, image.height // 2), Image.LANCZOS)
    image.save(path, optimize=True)
PY
    else
        offscreen "$@" --out "$out_file"
    fi
}

echo "Capturing desktop screenshots (offscreen, 1440x900)..."

offscreen --scenario flash-idle --theme light --language en --size 1440x900 \
    --firmware "$FW/demo_blinky.hex" --out "$OUT/flash-light.png"

offscreen --scenario flash-running --theme dark --language en --size 1440x900 \
    --firmware "$FW/demo_blinky.bin" --out "$OUT/flash-dark-progress.png"

offscreen --scenario flash-success --theme dark --language en --size 1440x900 \
    --firmware "$FW/demo_blinky.bin" --out "$OUT/flash-dark-success.png"

offscreen --scenario history --theme light --language en --size 1440x900 \
    --firmware "$FW/demo_blinky.bin" --out "$OUT/history-light.png"

offscreen --scenario settings --theme dark --language en --size 1440x900 \
    --out "$OUT/settings-dark.png"

offscreen --scenario language --theme light --language de --size 1440x900 \
    --out "$OUT/language-dialog-de.png"

offscreen --scenario flash-idle --theme light --language zh_CN --size 1440x900 \
    --firmware "$FW/demo_blinky.hex" --out "$OUT/flash-zh-CN.png"

offscreen --scenario devices --theme light --language en --size 1440x900 \
    --out "$OUT/devices-light.png"

offscreen --scenario shortcuts --theme light --language en --size 1440x900 \
    --out "$OUT/shortcuts-light.png"

echo "Capturing compact screenshots..."

capture_compact "$OUT/flash-mobile.png" --scenario flash-idle --theme light \
    --language en --size 390x844 --firmware "$FW/demo_blinky.hex"

capture_compact "$OUT/flash-mobile-success.png" --scenario flash-success --theme dark \
    --language en --size 390x844 --firmware "$FW/demo_blinky.bin"

capture_compact "$OUT/flash-mobile-de.png" --scenario flash-idle --theme light \
    --language de --size 360x640 --firmware "$FW/demo_blinky.hex"

echo "Screenshots written to $OUT"
ls -lh "$OUT"

