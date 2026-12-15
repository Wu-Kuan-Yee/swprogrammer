#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
#
# build-desktop.sh - configure, build and optionally test/install SWProgrammer
# for the host desktop platform (Linux, macOS, Windows via Git Bash/WSL, BSD).
#
# This script only builds; creating distributable packages is handled by
# package-macos.sh, package-linux.sh and package-windows.ps1.

set -euo pipefail

. "$(dirname "$0")/lib/common.sh"
SWP_LOG_TAG="build-desktop"

usage() {
    cat <<'EOF'
Usage: scripts/build-desktop.sh [options]

Configure and build SWProgrammer for the host desktop platform.

Options:
  --build-type TYPE     Release (default) or Debug
  --build-dir DIR       Build directory (default: build/desktop)
  --qt-prefix DIR       Qt prefix (default: $QT_ROOT, $QT_ROOT_DIR, $QTDIR, or
                        CMake's own search path)
  --tests               Build and run tests (default)
  --no-tests            Do not build or run tests
  --no-build            Configure only; skip building and testing
  --install             Run cmake --install after a successful build
  --prefix DIR          Install prefix for --install (default: build/desktop-install)
  --clean               Remove the build directory before configuring
  -h, --help            Show this help

Environment:
  QT_ROOT, QT_ROOT_DIR, QTDIR   Qt installation prefix
  CMAKE                         CMake executable (default: cmake)
  JOBS                          Parallel build jobs
  SWP_EXTRA_CMAKE_ARGS          Extra arguments passed to CMake (word-split)

Examples:
  scripts/build-desktop.sh
  scripts/build-desktop.sh --build-type Debug --tests
  scripts/build-desktop.sh --build-type Release --no-tests --install --prefix /tmp/swp
EOF
}

BUILD_TYPE="Release"
BUILD_DIR="${SWP_REPO_ROOT}/build/desktop"
QT_PREFIX=""
BUILD_TESTS=1
DO_BUILD=1
DO_INSTALL=0
INSTALL_PREFIX=""
CLEAN=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --build-type) BUILD_TYPE="${2:?--build-type needs a value}"; shift 2 ;;
        --build-type=*) BUILD_TYPE="${1#*=}"; shift ;;
        --build-dir) BUILD_DIR="${2:?--build-dir needs a value}"; shift 2 ;;
        --build-dir=*) BUILD_DIR="${1#*=}"; shift ;;
        --qt-prefix) QT_PREFIX="${2:?--qt-prefix needs a value}"; shift 2 ;;
        --qt-prefix=*) QT_PREFIX="${1#*=}"; shift ;;
        --tests) BUILD_TESTS=1; shift ;;
        --no-tests) BUILD_TESTS=0; shift ;;
        --no-build) DO_BUILD=0; shift ;;
        --install) DO_INSTALL=1; shift ;;
        --prefix) INSTALL_PREFIX="${2:?--prefix needs a value}"; shift 2 ;;
        --prefix=*) INSTALL_PREFIX="${1#*=}"; shift ;;
        --clean) CLEAN=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) swp_die "unknown option: $1 (try --help)" ;;
    esac
done

case "$BUILD_TYPE" in
    Release|Debug|RelWithDebInfo|MinSizeRel) ;;
    *) swp_die "unsupported --build-type '$BUILD_TYPE' (use Release or Debug)" ;;
esac

CMAKE_BIN="${CMAKE:-cmake}"
swp_require "$CMAKE_BIN" "install CMake 3.25+ (Qt 6.12 requirement) or set CMAKE"
swp_require ctest "part of CMake"

if [[ -z "$QT_PREFIX" ]]; then
    if QT_PREFIX="$(swp_qt_prefix)"; then
        swp_log "using Qt prefix from environment: ${QT_PREFIX}"
    else
        QT_PREFIX=""
        swp_log "no Qt prefix in QT_ROOT/QT_ROOT_DIR/QTDIR; relying on CMake's Qt search"
    fi
fi

if [[ -n "$QT_PREFIX" && ! -d "$QT_PREFIX" ]]; then
    swp_die "Qt prefix does not exist: ${QT_PREFIX}"
fi

BUILD_DIR="$(swp_abspath "$BUILD_DIR")"
if [[ "$CLEAN" -eq 1 ]]; then
    swp_log "removing ${BUILD_DIR}"
    rm -rf "$BUILD_DIR"
fi

CONFIGURE_ARGS=(
    "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}"
    "-DSWP_BUILD_TESTS=$([[ "$BUILD_TESTS" -eq 1 ]] && echo ON || echo OFF)"
)
if [[ -n "$QT_PREFIX" ]]; then
    CONFIGURE_ARGS+=("-DCMAKE_PREFIX_PATH=${QT_PREFIX}")
fi
if [[ -n "${SWP_EXTRA_CMAKE_ARGS:-}" ]]; then
    # Deliberate word splitting: SWP_EXTRA_CMAKE_ARGS is a convenience pass-through.
    # shellcheck disable=SC2206
    EXTRA_ARGS=(${SWP_EXTRA_CMAKE_ARGS})
    CONFIGURE_ARGS+=("${EXTRA_ARGS[@]}")
fi

swp_log "configuring ${BUILD_DIR} (${BUILD_TYPE}, tests=$([[ "$BUILD_TESTS" -eq 1 ]] && echo on || echo off))"
swp_configure "$CMAKE_BIN" "$BUILD_DIR" "${CONFIGURE_ARGS[@]}"

if [[ "$DO_BUILD" -eq 0 ]]; then
    swp_log "configure-only run complete; skipping build"
    exit 0
fi

swp_log "building"
swp_build "$BUILD_DIR" all

if [[ "$BUILD_TESTS" -eq 1 ]]; then
    if ctest --test-dir "$BUILD_DIR" -N 2>/dev/null | grep -q 'Total Tests: [1-9]'; then
        swp_log "running tests"
        ctest --test-dir "$BUILD_DIR" --output-on-failure
    else
        swp_warn "no tests are registered in ${BUILD_DIR}; skipping ctest"
    fi
fi

# Report the built artifact so callers can locate it without guessing.
case "$(uname -s)" in
    Darwin)
        APP="${BUILD_DIR}/src/swprogrammer.app"
        if [[ -d "$APP" ]]; then
            swp_log "built bundle: ${APP}"
        fi
        ;;
    *)
        for candidate in "${BUILD_DIR}/src/swprogrammer" "${BUILD_DIR}/src/swprogrammer.exe" \
                         "${BUILD_DIR}/src/${BUILD_TYPE}/swprogrammer.exe"; do
            if [[ -f "$candidate" ]]; then
                swp_log "built executable: ${candidate}"
                break
            fi
        done
        ;;
esac

if [[ "$DO_INSTALL" -eq 1 ]]; then
    if [[ -z "$INSTALL_PREFIX" ]]; then
        INSTALL_PREFIX="${BUILD_DIR}-install"
    fi
    INSTALL_PREFIX="$(swp_abspath "$INSTALL_PREFIX")"
    swp_log "installing to ${INSTALL_PREFIX}"
    "$CMAKE_BIN" --install "$BUILD_DIR" --prefix "$INSTALL_PREFIX" --config "$BUILD_TYPE"
fi
