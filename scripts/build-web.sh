#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
#
# build-web.sh - build SWProgrammer with Qt for WebAssembly and assemble a
# deployable static web bundle under dist/web.
#
# Qt for WebAssembly produces swprogrammer.js, swprogrammer.wasm, qtloader.js
# and a generic Qt HTML shell. This script keeps the JS/WASM/loader files,
# replaces the generic shell with packaging/web/index.html (branded loading
# screen, PWA manifest and icons), and optionally serves the result with
# packaging/web/serve.py.
#
# The WebAssembly build only offers the simulator and firmware inspection:
# browser sandboxes cannot open serial ports, mount UF2 volumes or spawn
# OpenOCD, and none of those transports are implemented over Web APIs.

set -euo pipefail

. "$(dirname "$0")/lib/common.sh"
SWP_LOG_TAG="build-web"

usage() {
    cat <<'EOF'
Usage: scripts/build-web.sh [options]

Build SWProgrammer for WebAssembly and assemble dist/web.

Options:
  --build-dir DIR         Build directory (default: build/web)
  --dist-dir DIR          Web bundle directory (default: dist/web)
  --qt-prefix DIR         Qt for WebAssembly kit prefix, e.g.
                          .../6.12.1/wasm_singlethread
                          (default: $WASM_QT_ROOT, $QT_ROOT, $QT_ROOT_DIR, $QTDIR)
  --host-qt DIR           Host Qt prefix if required by the kit
                          (default: $QT_HOST_PATH)
  --toolchain-file FILE   Use this CMake toolchain file with plain cmake instead
                          of the kit's qt-cmake wrapper
  --emsdk DIR             Emscripten SDK directory; sources emsdk_env.sh when
                          em++ is not already on PATH (default: $EMSDK)
  --multithreaded         Hint that the Qt wasm kit is built with threads; the
                          bundle then expects COOP/COEP headers (serve.py
                          --threads). Auto-detected from a kit whose directory
                          name contains "multithread".
  --initial-memory SIZE   Override QT_WASM_INITIAL_MEMORY (e.g. 64MB)
  --maximum-memory SIZE   Override QT_WASM_MAXIMUM_MEMORY (e.g. 2GB)
  --serve                 Serve the bundle after building (blocks until Ctrl+C)
  --port PORT             Port for --serve (default: 8080)
  --skip-build            Reuse an existing build directory
  --clean                 Remove the build directory and dist directory first
  --extra-cmake-args ARG  Extra arguments for CMake (single quoted string)
  -h, --help              Show this help

Environment:
  WASM_QT_ROOT / QT_ROOT / QT_ROOT_DIR / QTDIR   Qt for WebAssembly kit prefix
  EMSCRIPTEN or EMSDK      Emscripten SDK location (if em++ is not on PATH)
  QT_HOST_PATH             Host Qt prefix for host tools (if needed)
  SWP_WASM_INITIAL_MEMORY / SWP_WASM_MAXIMUM_MEMORY
  JOBS                     Parallel build jobs

Outputs (dist-dir):
  index.html, swprogrammer.js, swprogrammer.wasm, qtloader.js,
  manifest.webmanifest, icons/, optional qt_plugins.json + qt_qml_imports.json,
  SHA256SUMS

Examples:
  scripts/build-web.sh --qt-prefix "$HOME/Qt/6.12.1/wasm_singlethread" --serve
  scripts/build-web.sh --emsdk "$HOME/emsdk" --multithreaded
EOF
}

BUILD_DIR="${SWP_REPO_ROOT}/build/web"
DIST_DIR="${SWP_REPO_ROOT}/dist/web"
QT_PREFIX="${WASM_QT_ROOT:-}"
HOST_QT="${QT_HOST_PATH:-}"
TOOLCHAIN_FILE="${QT_TOOLCHAIN_FILE:-}"
EMSDK_DIR="${EMSDK:-}"
MULTITHREADED="${SWP_WASM_MULTITHREADED:-}"
INITIAL_MEMORY="${SWP_WASM_INITIAL_MEMORY:-}"
MAXIMUM_MEMORY="${SWP_WASM_MAXIMUM_MEMORY:-}"
DO_SERVE=0
PORT="8080"
SKIP_BUILD=0
CLEAN=0
EXTRA_CMAKE_ARGS_OPT=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --build-dir) BUILD_DIR="${2:?--build-dir needs a value}"; shift 2 ;;
        --build-dir=*) BUILD_DIR="${1#*=}"; shift ;;
        --dist-dir) DIST_DIR="${2:?--dist-dir needs a value}"; shift 2 ;;
        --dist-dir=*) DIST_DIR="${1#*=}"; shift ;;
        --qt-prefix) QT_PREFIX="${2:?--qt-prefix needs a value}"; shift 2 ;;
        --qt-prefix=*) QT_PREFIX="${1#*=}"; shift ;;
        --host-qt) HOST_QT="${2:?--host-qt needs a value}"; shift 2 ;;
        --host-qt=*) HOST_QT="${1#*=}"; shift ;;
        --toolchain-file) TOOLCHAIN_FILE="${2:?--toolchain-file needs a value}"; shift 2 ;;
        --toolchain-file=*) TOOLCHAIN_FILE="${1#*=}"; shift ;;
        --emsdk) EMSDK_DIR="${2:?--emsdk needs a value}"; shift 2 ;;
        --emsdk=*) EMSDK_DIR="${1#*=}"; shift ;;
        --multithreaded) MULTITHREADED=1; shift ;;
        --initial-memory) INITIAL_MEMORY="${2:?--initial-memory needs a value}"; shift 2 ;;
        --initial-memory=*) INITIAL_MEMORY="${1#*=}"; shift ;;
        --maximum-memory) MAXIMUM_MEMORY="${2:?--maximum-memory needs a value}"; shift 2 ;;
        --maximum-memory=*) MAXIMUM_MEMORY="${1#*=}"; shift ;;
        --serve) DO_SERVE=1; shift ;;
        --port) PORT="${2:?--port needs a value}"; shift 2 ;;
        --port=*) PORT="${1#*=}"; shift ;;
        --skip-build) SKIP_BUILD=1; shift ;;
        --clean) CLEAN=1; shift ;;
        --extra-cmake-args) EXTRA_CMAKE_ARGS_OPT="${2:?--extra-cmake-args needs a value}"; shift 2 ;;
        --extra-cmake-args=*) EXTRA_CMAKE_ARGS_OPT="${1#*=}"; shift ;;
        -h|--help) usage; exit 0 ;;
        *) swp_die "unknown option: $1 (try --help)" ;;
    esac
done

CMAKE_BIN="${CMAKE:-cmake}"
swp_require "$CMAKE_BIN" "install CMake or set CMAKE"
swp_require python3 "needed to assemble index.html"

if [[ -z "$QT_PREFIX" ]]; then
    if QT_PREFIX="$(swp_qt_prefix)"; then
        :
    else
        swp_die "no Qt for WebAssembly kit given; pass --qt-prefix or set WASM_QT_ROOT/QT_ROOT"
    fi
fi
QT_PREFIX="$(swp_abspath "$QT_PREFIX")"
[[ -d "$QT_PREFIX" ]] || swp_die "Qt prefix does not exist: ${QT_PREFIX}"

QT_CMAKE="${QT_PREFIX}/bin/qt-cmake"
KIT_TOOLCHAIN="${QT_PREFIX}/lib/cmake/Qt6/qt.toolchain.cmake"
if [[ -z "$TOOLCHAIN_FILE" && -f "$KIT_TOOLCHAIN" ]]; then
    TOOLCHAIN_FILE="$KIT_TOOLCHAIN"
fi
if [[ "$SKIP_BUILD" -eq 0 && ! -x "$QT_CMAKE" && -z "$TOOLCHAIN_FILE" ]]; then
    swp_die "Qt kit '${QT_PREFIX}' has neither bin/qt-cmake nor lib/cmake/Qt6/qt.toolchain.cmake; is this a Qt for WebAssembly kit?"
fi

# Auto-detect threaded kits from the conventional directory name.
if [[ -z "$MULTITHREADED" ]]; then
    case "$(basename "$QT_PREFIX")" in
        *multithread*) MULTITHREADED=1 ;;
        *) MULTITHREADED=0 ;;
    esac
fi

if [[ -n "$HOST_QT" ]]; then
    HOST_QT="$(swp_abspath "$HOST_QT")"
    [[ -d "$HOST_QT" ]] || swp_die "host Qt prefix does not exist: ${HOST_QT}"
    export QT_HOST_PATH="$HOST_QT"
fi

# Emscripten: Qt's wasm toolchain needs emcc/em++ on PATH.
if ! swp_have em++; then
    if [[ -z "$EMSDK_DIR" && -n "${EMSCRIPTEN:-}" ]]; then
        EMSDK_DIR="$EMSCRIPTEN"
    fi
    if [[ -n "$EMSDK_DIR" && -f "${EMSDK_DIR}/emsdk_env.sh" ]]; then
        swp_log "activating Emscripten SDK from ${EMSDK_DIR}"
        # emsdk_env.sh is not nounset-safe.
        set +u
        # shellcheck disable=SC1091
        . "${EMSDK_DIR}/emsdk_env.sh" >/dev/null 2>&1 || true
        set -u
    fi
fi
if ! swp_have em++; then
    swp_die "em++ not found. Install Emscripten (Qt 6.12 targets Emscripten 5.0.5), source emsdk_env.sh, or pass --emsdk <dir>."
fi
if ! swp_have emcc; then
    swp_die "emcc not found; the Emscripten environment is incomplete"
fi
swp_log "Emscripten: $(em++ --version 2>/dev/null | head -n 1)"

VERSION="$(swp_project_version)"
[[ -n "$VERSION" ]] || swp_die "could not read project version from CMakeLists.txt"

BUILD_DIR="$(swp_abspath "$BUILD_DIR")"
DIST_DIR="$(swp_abspath "$DIST_DIR")"
if [[ "$CLEAN" -eq 1 ]]; then
    swp_log "removing ${BUILD_DIR} and ${DIST_DIR}"
    rm -rf "$BUILD_DIR" "$DIST_DIR"
fi

# ---------------------------------------------------------------------------
# Configure and build
# ---------------------------------------------------------------------------
if [[ "$SKIP_BUILD" -eq 0 ]]; then
    CONFIGURE_ARGS=(
        "-DCMAKE_BUILD_TYPE=Release"
        "-DSWP_BUILD_TESTS=OFF"
    )
    if [[ -n "$HOST_QT" ]]; then
        CONFIGURE_ARGS+=("-DQT_HOST_PATH=${HOST_QT}")
    fi
    if [[ -n "$INITIAL_MEMORY" ]]; then
        CONFIGURE_ARGS+=("-DSWP_WASM_INITIAL_MEMORY=${INITIAL_MEMORY}")
    fi
    if [[ -n "$MAXIMUM_MEMORY" ]]; then
        CONFIGURE_ARGS+=("-DSWP_WASM_MAXIMUM_MEMORY=${MAXIMUM_MEMORY}")
    fi
    if [[ "$MULTITHREADED" == "1" ]]; then
        CONFIGURE_ARGS+=("-DSWP_WASM_MULTITHREADED=ON")
    fi
    if [[ -n "$EXTRA_CMAKE_ARGS_OPT" ]]; then
        # shellcheck disable=SC2206
        EXTRA_ARGS=(${EXTRA_CMAKE_ARGS_OPT})
        CONFIGURE_ARGS+=("${EXTRA_ARGS[@]}")
    fi
    if [[ -n "${SWP_EXTRA_CMAKE_ARGS:-}" ]]; then
        # shellcheck disable=SC2206
        EXTRA_ARGS=(${SWP_EXTRA_CMAKE_ARGS})
        CONFIGURE_ARGS+=("${EXTRA_ARGS[@]}")
    fi

    swp_log "configuring ${BUILD_DIR} for WebAssembly"
    if [[ -x "$QT_CMAKE" && -z "${QT_TOOLCHAIN_FILE:-}" ]]; then
        swp_configure "$QT_CMAKE" "$BUILD_DIR" "${CONFIGURE_ARGS[@]}"
    else
        swp_configure "$CMAKE_BIN" "$BUILD_DIR" \
            "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}" "${CONFIGURE_ARGS[@]}"
    fi

    swp_log "building swprogrammer (WebAssembly)"
    swp_build "$BUILD_DIR" swprogrammer
else
    swp_log "reusing existing build in ${BUILD_DIR}"
fi

# Locate the generated WebAssembly outputs.
JS_SRC="$(find "$BUILD_DIR" -maxdepth 3 -type f -name 'swprogrammer.js' | head -n 1 || true)"
WASM_SRC="$(find "$BUILD_DIR" -maxdepth 3 -type f -name 'swprogrammer.wasm' | head -n 1 || true)"
QTLOADER_SRC="$(find "$BUILD_DIR" -maxdepth 3 -type f -name 'qtloader.js' | head -n 1 || true)"
[[ -n "$JS_SRC" && -f "$JS_SRC" ]] || swp_die "swprogrammer.js not found under ${BUILD_DIR}; did the WebAssembly build succeed?"
[[ -n "$WASM_SRC" && -f "$WASM_SRC" ]] || swp_die "swprogrammer.wasm not found under ${BUILD_DIR}; did the WebAssembly build succeed?"
[[ -n "$QTLOADER_SRC" && -f "$QTLOADER_SRC" ]] || swp_die "qtloader.js not found under ${BUILD_DIR}"
BUILD_OUT_DIR="$(dirname "$JS_SRC")"

# ---------------------------------------------------------------------------
# Assemble dist/web
# ---------------------------------------------------------------------------
rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR/icons"

swp_log "assembling web bundle in ${DIST_DIR}"
cp -f "$JS_SRC" "${DIST_DIR}/swprogrammer.js"
cp -f "$WASM_SRC" "${DIST_DIR}/swprogrammer.wasm"
cp -f "$QTLOADER_SRC" "${DIST_DIR}/qtloader.js"
cp -f "${SWP_REPO_ROOT}/packaging/web/manifest.webmanifest" "${DIST_DIR}/manifest.webmanifest"
cp -R "${SWP_REPO_ROOT}/packaging/web/icons/." "${DIST_DIR}/icons/"

# Shared Qt for WebAssembly builds preload plugins and QML imports through
# qtloader; static builds have no preload list. Detect from the build output.
PRELOAD_JS=""
if [[ -f "${BUILD_OUT_DIR}/qt_plugins.json" && -f "${BUILD_OUT_DIR}/qt_qml_imports.json" ]]; then
    cp -f "${BUILD_OUT_DIR}/qt_plugins.json" "${DIST_DIR}/qt_plugins.json"
    cp -f "${BUILD_OUT_DIR}/qt_qml_imports.json" "${DIST_DIR}/qt_qml_imports.json"
    PRELOAD_JS="preload: ['qt_plugins.json', 'qt_qml_imports.json'],"
    swp_log "shared Qt wasm build detected: preloading qt_plugins.json and qt_qml_imports.json"
fi

python3 - "${SWP_REPO_ROOT}/packaging/web/index.html" "${DIST_DIR}/index.html" "$PRELOAD_JS" <<'PY'
import sys

src, dst, preload = sys.argv[1], sys.argv[2], sys.argv[3]
with open(src, encoding="utf-8") as fh:
    html = fh.read()
marker = "/*__SWP_PRELOAD__*/"
if marker not in html:
    raise SystemExit(f"index.html template is missing {marker}")
html = html.replace(marker, preload, 1)
with open(dst, "w", encoding="utf-8") as fh:
    fh.write(html)
PY

# Sanity checks on the assembled bundle.
if ! grep -q 'swprogrammer_entry' "${DIST_DIR}/swprogrammer.js"; then
    swp_die "swprogrammer.js does not define swprogrammer_entry; packaging/web/index.html expects that export name."
fi
if ! grep -q 'swprogrammer.wasm' "${DIST_DIR}/swprogrammer.js"; then
    swp_warn "swprogrammer.js does not mention swprogrammer.wasm; verify the wasm file name matches."
fi
for required in index.html swprogrammer.js swprogrammer.wasm qtloader.js manifest.webmanifest icons/icon-192.png icons/icon-512.png; do
    [[ -e "${DIST_DIR}/${required}" ]] || swp_die "web bundle is missing ${required}"
done

# Emit checksums for the static bundle (handy for CDN uploads).
(
    cd "$DIST_DIR"
    files=(index.html manifest.webmanifest swprogrammer.js swprogrammer.wasm qtloader.js)
    for extra in qt_plugins.json qt_qml_imports.json; do
        [[ -f "$extra" ]] && files+=("$extra")
    done
    swp_write_checksums "SHA256SUMS" "${files[@]}"
)

swp_log "web bundle ready: ${DIST_DIR}"
swp_log "  index.html: $(ls -lh "${DIST_DIR}/index.html" | awk '{print $5}'), swprogrammer.wasm: $(ls -lh "${DIST_DIR}/swprogrammer.wasm" | awk '{print $5}')"
if [[ "$MULTITHREADED" == "1" ]]; then
    swp_log "this build expects cross-origin isolation: serve with COOP/COEP headers (packaging/web/serve.py --threads)."
else
    swp_log "single-threaded build: any static web server works; for local testing run packaging/web/serve.py."
fi
swp_log "capability note: browser builds provide the simulator and firmware inspection only;"
swp_log "serial, UF2 volume and OpenOCD transports are unavailable."

if [[ "$DO_SERVE" -eq 1 ]]; then
    SERVE_ARGS=("${DIST_DIR}" "--port" "${PORT}")
    if [[ "$MULTITHREADED" == "1" ]]; then
        SERVE_ARGS+=("--threads")
    fi
    swp_log "starting local server: python3 packaging/web/serve.py ${SERVE_ARGS[*]}"
    exec python3 "${SWP_REPO_ROOT}/packaging/web/serve.py" "${SERVE_ARGS[@]}"
fi
