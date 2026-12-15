#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
#
# package-macos.sh - build, deploy, sign and package SWProgrammer for macOS.
#
# Flow:
#   1. configure/build the Release bundle (Ninja)
#   2. macdeployqt: copy Qt frameworks, plugins and QML imports into the .app
#   3. cmake --install into a staging tree (adds docs inside the bundle)
#   4. codesign the staged bundle (ad-hoc by default; identity optional)
#   5. verify the signature and that no build-host Qt paths remain
#   6. create a ZIP (always) and a UDZO DMG with an Applications symlink
#
# Signing/notarization credentials are never stored in the repository; pass
# them through environment variables or flags. Notarization is documented in
# docs/packaging.md and intentionally left to the release operator.

set -euo pipefail

. "$(dirname "$0")/lib/common.sh"
SWP_LOG_TAG="package-macos"

usage() {
    cat <<'EOF'
Usage: scripts/package-macos.sh [options]

Build and package SWProgrammer on macOS.

Options:
  --build-dir DIR         Build directory (default: build/macos-package)
  --dist-dir DIR          Artifact directory (default: dist/macos)
  --qt-prefix DIR         Qt prefix (default: $QT_ROOT, $QT_ROOT_DIR, $QTDIR,
                          or macdeployqt found on PATH)
  --identity IDENTITY     codesign identity (default: ad-hoc "-"; or
                          $MACOS_SIGNING_IDENTITY). Use a "Developer ID
                          Application: ..." identity for distribution.
  --entitlements FILE     Entitlements plist for codesign
                          (default: $SWP_MACOS_ENTITLEMENTS; e.g.
                          packaging/macos/SWProgrammer.entitlements)
  --no-codesign           Skip codesign (macdeployqt still deploys frameworks;
                          the resulting app is not runnable on Apple Silicon
                          without an ad-hoc signature)
  --deployment-target VER Override the auto-detected macOS minimum version
                          (passed as CMAKE_OSX_DEPLOYMENT_TARGET)
  --no-dmg                Skip DMG creation (ZIP only; useful in sandboxes
                          where hdiutil cannot create disk images)
  --no-zip                Skip ZIP creation
  --skip-build            Reuse an existing build directory
  --keep-stage            Keep the staging tree under the build directory
  --clean                 Remove the build directory before configuring
  -h, --help              Show this help

Environment:
  QT_ROOT, QT_ROOT_DIR, QTDIR   Qt installation prefix
  MACOS_SIGNING_IDENTITY        Default codesign identity
  MACOS_TIMESTAMP=1             Add a secure timestamp when signing (requires
                                network; needed for notarization)
  SWP_MACOS_ENTITLEMENTS        Default entitlements file
  SWP_EXTRA_CMAKE_ARGS          Extra CMake arguments (word-split)
  JOBS                          Parallel build jobs

Artifacts (dist-dir):
  SWProgrammer-<version>-macOS-<arch>.dmg
  SWProgrammer-<version>-macOS-<arch>.zip
  SHA256SUMS

Examples:
  scripts/package-macos.sh
  scripts/package-macos.sh --identity "Developer ID Application: Example (TEAMID)"
  scripts/package-macos.sh --no-dmg --deployment-target 14.4
EOF
}

BUILD_DIR="${SWP_REPO_ROOT}/build/macos-package"
DIST_DIR="${SWP_REPO_ROOT}/dist/macos"
QT_PREFIX=""
IDENTITY="${MACOS_SIGNING_IDENTITY:-}"
ENTITLEMENTS="${SWP_MACOS_ENTITLEMENTS:-}"
DO_CODESIGN=1
DO_DMG=1
DO_ZIP=1
SKIP_BUILD=0
KEEP_STAGE=0
CLEAN=0
DEPLOYMENT_TARGET="${MACOS_DEPLOYMENT_TARGET:-}"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --build-dir) BUILD_DIR="${2:?--build-dir needs a value}"; shift 2 ;;
        --build-dir=*) BUILD_DIR="${1#*=}"; shift ;;
        --dist-dir) DIST_DIR="${2:?--dist-dir needs a value}"; shift 2 ;;
        --dist-dir=*) DIST_DIR="${1#*=}"; shift ;;
        --qt-prefix) QT_PREFIX="${2:?--qt-prefix needs a value}"; shift 2 ;;
        --qt-prefix=*) QT_PREFIX="${1#*=}"; shift ;;
        --identity) IDENTITY="${2:?--identity needs a value}"; shift 2 ;;
        --identity=*) IDENTITY="${1#*=}"; shift ;;
        --entitlements) ENTITLEMENTS="${2:?--entitlements needs a value}"; shift 2 ;;
        --entitlements=*) ENTITLEMENTS="${1#*=}"; shift ;;
        --no-codesign) DO_CODESIGN=0; shift ;;
        --deployment-target) DEPLOYMENT_TARGET="${2:?--deployment-target needs a value}"; shift 2 ;;
        --deployment-target=*) DEPLOYMENT_TARGET="${1#*=}"; shift ;;
        --no-dmg) DO_DMG=0; shift ;;
        --no-zip) DO_ZIP=0; shift ;;
        --skip-build) SKIP_BUILD=1; shift ;;
        --keep-stage) KEEP_STAGE=1; shift ;;
        --clean) CLEAN=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) swp_die "unknown option: $1 (try --help)" ;;
    esac
done

if [[ "$(uname -s)" != "Darwin" ]]; then
    swp_die "package-macos.sh must run on macOS (current host: $(uname -s))"
fi

CMAKE_BIN="${CMAKE:-cmake}"
swp_require "$CMAKE_BIN" "install CMake or set CMAKE"
swp_require macdeployqt "install Qt for macOS or add its bin directory to PATH"
swp_require codesign "part of Xcode command line tools"
swp_require ditto "part of macOS"
swp_require otool "part of Xcode command line tools"
if [[ "$DO_DMG" -eq 1 ]]; then
    swp_require hdiutil "part of macOS; use --no-dmg to skip DMG creation"
fi

if [[ -z "$QT_PREFIX" ]]; then
    QT_PREFIX="$(swp_qt_prefix || true)"
fi
if [[ -n "$QT_PREFIX" && ! -d "$QT_PREFIX" ]]; then
    swp_die "Qt prefix does not exist: ${QT_PREFIX}"
fi

MACDEPLOYQT="$(command -v macdeployqt)"
if [[ -n "$QT_PREFIX" && -x "${QT_PREFIX}/bin/macdeployqt" ]]; then
    MACDEPLOYQT="${QT_PREFIX}/bin/macdeployqt"
fi

# Directories used to resolve @rpath dependencies of Qt plugins that are not
# directly linked by the application. Package-manager Qt builds sometimes
# install optional frameworks (e.g. VirtualKeyboard, Pdf) outside the
# per-module directories that macdeployqt derives from the linked libraries;
# adding the Qt prefix lib directory (and the prefix enclosing macdeployqt)
# lets macdeployqt resolve them instead of emitting rpath errors.
MACDEPLOY_LIBPATHS=()
append_libpath() {
    local dir="$1"
    local existing
    [[ -d "$dir" ]] || return 0
    for existing in "${MACDEPLOY_LIBPATHS[@]+"${MACDEPLOY_LIBPATHS[@]}"}"; do
        if [[ "$existing" == "-libpath=${dir}" ]]; then
            return 0
        fi
    done
    MACDEPLOY_LIBPATHS+=("-libpath=${dir}")
}
if [[ -n "$QT_PREFIX" && -d "${QT_PREFIX}/lib" ]]; then
    append_libpath "${QT_PREFIX}/lib"
fi
_md_bin_dir="$(cd "$(dirname "$MACDEPLOYQT")" && pwd -P)"
_md_prefix="$(cd "${_md_bin_dir}/.." && pwd -P)"
if [[ -d "${_md_prefix}/lib" ]]; then
    append_libpath "${_md_prefix}/lib"
fi
if [[ -d "${_md_prefix}/Frameworks" ]]; then
    append_libpath "${_md_prefix}/Frameworks"
fi
unset _md_bin_dir _md_prefix

VERSION="$(swp_project_version)"
[[ -n "$VERSION" ]] || swp_die "could not read project version from CMakeLists.txt"

BUILD_DIR="$(swp_abspath "$BUILD_DIR")"
DIST_DIR="$(swp_abspath "$DIST_DIR")"
if [[ "$CLEAN" -eq 1 ]]; then
    swp_log "removing ${BUILD_DIR}"
    rm -rf "$BUILD_DIR"
fi
mkdir -p "$DIST_DIR"

# ---------------------------------------------------------------------------
# 1. Configure and build
# ---------------------------------------------------------------------------
if [[ "$SKIP_BUILD" -eq 0 ]]; then
    CONFIGURE_ARGS=(
        "-DCMAKE_BUILD_TYPE=Release"
        "-DSWP_BUILD_TESTS=OFF"
    )
    if [[ -n "$QT_PREFIX" ]]; then
        CONFIGURE_ARGS+=("-DCMAKE_PREFIX_PATH=${QT_PREFIX}")
    fi
    if [[ -n "$DEPLOYMENT_TARGET" ]]; then
        CONFIGURE_ARGS+=("-DCMAKE_OSX_DEPLOYMENT_TARGET=${DEPLOYMENT_TARGET}")
    fi
    if [[ -n "${SWP_EXTRA_CMAKE_ARGS:-}" ]]; then
        # shellcheck disable=SC2206
        EXTRA_ARGS=(${SWP_EXTRA_CMAKE_ARGS})
        CONFIGURE_ARGS+=("${EXTRA_ARGS[@]}")
    fi
    swp_log "configuring ${BUILD_DIR}"
    swp_configure "$CMAKE_BIN" "$BUILD_DIR" "${CONFIGURE_ARGS[@]}"
    swp_log "building swprogrammer (Release)"
    swp_build "$BUILD_DIR" swprogrammer
else
    swp_log "reusing existing build in ${BUILD_DIR}"
fi

APP="${BUILD_DIR}/src/swprogrammer.app"
[[ -d "$APP" ]] || swp_die "application bundle not found: ${APP} (build first, or drop --skip-build)"
[[ -x "$APP/Contents/MacOS/swprogrammer" ]] || swp_die "executable not found in ${APP}"

# Determine artifact architecture from the built binary (universal builds are
# labelled "universal" instead of the host architecture).
APP_ARCH="$(swp_arch_name)"
if swp_have lipo; then
    LIPO_ARCHS="$(lipo -archs "$APP/Contents/MacOS/swprogrammer" 2>/dev/null || true)"
    case "$LIPO_ARCHS" in
        *"arm64"*"x86_64"*|*"x86_64"*"arm64"*) APP_ARCH="universal" ;;
    esac
fi

# ---------------------------------------------------------------------------
# 2. Deploy Qt frameworks, plugins and QML imports into the build bundle
# ---------------------------------------------------------------------------
swp_log "running macdeployqt (${MACDEPLOYQT})"
MACDEPLOY_ARGS=(
    "$APP"
    "-qmldir=${SWP_REPO_ROOT}/src/qml"
    "-always-overwrite"
    "-verbose=2"
)
MACDEPLOY_ARGS+=("${MACDEPLOY_LIBPATHS[@]+"${MACDEPLOY_LIBPATHS[@]}"}")
if [[ "$DO_CODESIGN" -eq 0 ]]; then
    MACDEPLOY_ARGS+=("-no-codesign")
elif [[ -n "$IDENTITY" && "$IDENTITY" != "-" ]]; then
    MACDEPLOY_ARGS+=("-codesign=${IDENTITY}" "-hardened-runtime")
    if [[ "${MACOS_TIMESTAMP:-0}" == "1" ]]; then
        MACDEPLOY_ARGS+=("-timestamp")
    fi
fi
MACDEPLOY_LOG="${BUILD_DIR}/macdeployqt.log"
set +e
"$MACDEPLOYQT" "${MACDEPLOY_ARGS[@]}" 2>&1 | tee "$MACDEPLOY_LOG"
MACDEPLOY_RC="${PIPESTATUS[0]}"
set -e
if [[ "$MACDEPLOY_RC" -ne 0 ]]; then
    swp_die "macdeployqt failed with exit code ${MACDEPLOY_RC}; see ${MACDEPLOY_LOG}"
fi
MACDEPLOY_ERRORS="$(grep -c '^ERROR:' "$MACDEPLOY_LOG" 2>/dev/null || true)"
if [[ -n "$MACDEPLOY_ERRORS" && "$MACDEPLOY_ERRORS" != "0" ]]; then
    swp_warn "macdeployqt reported ${MACDEPLOY_ERRORS} rpath/plugin warning(s); see ${MACDEPLOY_LOG}"
    swp_warn "these usually come from optional Qt QML modules installed alongside Qt (e.g. VirtualKeyboard/Pdf)."
fi

# macdeployqt must have copied the Qt frameworks; fail early with a clear
# message if the bundle was linked against non-relocatable Qt libraries.
if [[ ! -d "$APP/Contents/Frameworks" ]]; then
    swp_warn "macdeployqt produced no Contents/Frameworks; the bundle may still link against the build host's Qt (static Qt build?)"
fi

# ---------------------------------------------------------------------------
# 3. Stage the install tree (adds documentation inside the bundle)
# ---------------------------------------------------------------------------
if [[ "$KEEP_STAGE" -eq 1 ]]; then
    STAGE_DIR="${BUILD_DIR}-stage"
else
    STAGE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/swp-macos-stage.XXXXXX")"
    trap 'rm -rf "$STAGE_DIR"' EXIT
fi
rm -rf "$STAGE_DIR"
mkdir -p "$STAGE_DIR"
swp_log "staging install tree in ${STAGE_DIR}"
"$CMAKE_BIN" --install "$BUILD_DIR" --prefix "$STAGE_DIR" --config Release >/dev/null

STAGE_APP="${STAGE_DIR}/swprogrammer.app"
[[ -d "$STAGE_APP" ]] || swp_die "staged bundle not found: ${STAGE_APP}"

# ---------------------------------------------------------------------------
# 4. Sign the staged bundle (after docs were added, so the seal is valid)
# ---------------------------------------------------------------------------
SIGN_IDENTITY="${IDENTITY:--}"
if [[ "$DO_CODESIGN" -eq 1 ]]; then
    swp_log "codesigning staged bundle with identity: ${SIGN_IDENTITY}"
    SIGN_ARGS=("--force" "--sign" "${SIGN_IDENTITY}")
    if [[ "$SIGN_IDENTITY" != "-" ]]; then
        SIGN_ARGS+=("--options" "runtime")
    fi
    if [[ -n "$ENTITLEMENTS" ]]; then
        [[ -f "$ENTITLEMENTS" ]] || swp_die "entitlements file not found: ${ENTITLEMENTS}"
        SIGN_ARGS+=("--entitlements" "$ENTITLEMENTS")
    fi
    if [[ "${MACOS_TIMESTAMP:-0}" == "1" && "$SIGN_IDENTITY" != "-" ]]; then
        SIGN_ARGS+=("--timestamp")
    fi
    codesign "${SIGN_ARGS[@]}" "$STAGE_APP"
else
    swp_warn "skipping codesign (--no-codesign); the bundle may not launch on Apple Silicon"
fi

# ---------------------------------------------------------------------------
# 5. Verification
# ---------------------------------------------------------------------------
if [[ "$DO_CODESIGN" -eq 1 ]]; then
    swp_log "verifying code signature"
    codesign --verify --deep --strict --verbose=2 "$STAGE_APP" 2>&1 | sed 's/^/    /' || {
        swp_warn "codesign --verify reported problems; inspect the output above"
    }
fi

# Ensure the deployed bundle does not reference the Qt installation on the
# build host (macdeployqt rewrites install names to @rpath). System libraries
# (/usr/lib, /System) are expected.
swp_log "checking linked libraries for build-host paths"
HOST_QT_PATHS="$(otool -L "$STAGE_APP/Contents/MacOS/swprogrammer" | awk 'NR>1 {print $1}' \
    | grep -E '^/(opt|usr/local|Users|home|Volumes)/' | grep -vE '^/usr/lib/|^/System/' || true)"
if [[ -n "$HOST_QT_PATHS" ]]; then
    swp_warn "main executable still references non-relocatable paths:"
    printf '%s\n' "$HOST_QT_PATHS" | sed 's/^/    /' >&2
    swp_warn "the DMG/ZIP will only run on machines with those libraries installed"
else
    swp_log "no build-host library paths remain in the main executable"
fi

if [[ -d "$STAGE_APP/Contents/Resources/qml" ]]; then
    swp_log "QML imports deployed to Contents/Resources/qml"
else
    swp_warn "Contents/Resources/qml not found; QML modules may be missing from the bundle"
fi

# ---------------------------------------------------------------------------
# 6. Artifacts
# ---------------------------------------------------------------------------
ARTIFACTS=()
ZIP_PATH="${DIST_DIR}/SWProgrammer-${VERSION}-macOS-${APP_ARCH}.zip"
DMG_PATH="${DIST_DIR}/SWProgrammer-${VERSION}-macOS-${APP_ARCH}.dmg"

if [[ "$DO_ZIP" -eq 1 ]]; then
    rm -f "$ZIP_PATH"
    swp_log "creating ZIP: ${ZIP_PATH}"
    ditto -c -k --keepParent "$STAGE_APP" "$ZIP_PATH"
    ARTIFACTS+=("$ZIP_PATH")
fi

if [[ "$DO_DMG" -eq 1 ]]; then
    DMG_ROOT="${BUILD_DIR}-dmg-root"
    rm -rf "$DMG_ROOT"
    mkdir -p "$DMG_ROOT"
    cp -R "$STAGE_APP" "$DMG_ROOT/swprogrammer.app"
    ln -s /Applications "$DMG_ROOT/Applications"
    rm -f "$DMG_PATH"
    swp_log "creating DMG: ${DMG_PATH}"
    if hdiutil create -volname "SWProgrammer ${VERSION}" -srcfolder "$DMG_ROOT" \
            -ov -format UDZO "$DMG_PATH" >/dev/null; then
        ARTIFACTS+=("$DMG_PATH")
        swp_log "created DMG successfully"
    else
        swp_warn "hdiutil could not create a disk image (sandboxed session or restricted environment)."
        swp_warn "The ZIP is still available. Re-run on a normal macOS desktop session to produce the DMG."
    fi
    if [[ "$KEEP_STAGE" -eq 0 ]]; then
        rm -rf "$DMG_ROOT"
    fi
fi

if [[ ${#ARTIFACTS[@]} -gt 0 ]]; then
    swp_log "writing SHA256SUMS"
    (
        cd "$DIST_DIR"
        swp_write_checksums "SHA256SUMS" "${ARTIFACTS[@]}"
    )
    swp_log "artifacts:"
    for artifact in "${ARTIFACTS[@]}"; do
        swp_log "  ${artifact}"
    done
    swp_log "checksums: ${DIST_DIR}/SHA256SUMS"
fi

if [[ "$DO_CODESIGN" -eq 1 && "$SIGN_IDENTITY" != "-" && "${MACOS_TIMESTAMP:-0}" == "1" ]]; then
    swp_log "notarization is not automated; see docs/packaging.md for the xcrun notarytool steps"
fi
