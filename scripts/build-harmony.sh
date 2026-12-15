#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
#
# build-harmony.sh - build SWProgrammer for HarmonyOS NEXT with Qt 6.12.
#
# Qt 6.12 supports HarmonyOS as a technology preview. A Qt for HarmonyOS kit is
# required (arm64-v8a for devices, x86_64 for the emulator), together with the
# OpenHarmony SDK and its hvigor build tool. This script:
#
#   1. configures the project with the HarmonyOS Qt kit and builds the
#      application library (libswprogrammer.so)
#   2. runs harmonydeployqt against the generated deployment settings file,
#      which creates/refreshes the DevEco Studio project and (unless
#      --project-only) invokes hvigor to produce the HAP
#   3. verifies the generated app.json5 / module.json5 / QtAppConstants.ets
#      match the expected application identity and icon
#   4. copies the HAP to dist/harmony and writes SHA256SUMS
#
# Signing is supplied only through environment variables (see
# packaging/harmony/harmony.env.example); values are validated and never
# written to disk or printed.

set -euo pipefail

. "$(dirname "$0")/lib/common.sh"
SWP_LOG_TAG="build-harmony"

usage() {
    cat <<'EOF'
Usage: scripts/build-harmony.sh [options]

Build SWProgrammer for HarmonyOS NEXT (Qt 6.12 technology preview).

Options:
  --debug                Build the debug HAP (default)
  --release              Build the release HAP (passed to harmonydeployqt)
  --arch ARCH            Target ABI: arm64-v8a (default) or x86_64 (emulator);
                         passed as SWP_HARMONYOS_TARGET_ARCHS
  --build-dir DIR        Build directory (default: build/harmonyos)
  --dist-dir DIR         Artifact directory (default: dist/harmony)
  --qt-prefix DIR        Qt for HarmonyOS kit prefix
                         (default: $HARMONYOS_QT_ROOT, $QT_ROOT, $QT_ROOT_DIR, $QTDIR)
  --host-qt DIR          Host Qt prefix containing host tools such as
                         harmonydeployqt (default: $QT_HOST_PATH)
  --hvigor PATH          hvigorw executable (default: $QT_HARMONYOS_HVIGOR,
                         $HARMONYOS_HVIGOR, or auto-detected by harmonydeployqt)
  --project-only         Generate the DevEco Studio project with
                         harmonydeployqt --no-build; do not run hvigor
  --require-sign         Fail unless complete QT_HARMONYOS_SIGNING_* variables
                         are provided
  --install              Install the HAP to a connected device via hdc
  --verbose              Verbose harmonydeployqt output
  --skip-build           Reuse an existing build directory (skip CMake configure
                         and library build)
  --clean                Remove the build directory before configuring
  --extra-cmake-args ARG Extra arguments for CMake (single quoted string)
  -h, --help             Show this help

Environment:
  HARMONYOS_QT_ROOT / QT_ROOT / QT_ROOT_DIR / QTDIR
        Qt for HarmonyOS kit prefix (e.g. <qt>/harmonyos_arm64_v8a)
  QT_HOST_PATH
        Host Qt prefix (host tools, e.g. harmonydeployqt)
  OHOS_SDK_ROOT
        OpenHarmony SDK root (used by the Qt toolchain and harmonydeployqt)
  QT_HARMONYOS_HVIGOR
        Path to hvigorw (also accepts HARMONYOS_HVIGOR)
  QT_HARMONYOS_HDC
        Path to hdc (only needed with --install)
  QT_HARMONYOS_SIGNING_CERT_PATH, QT_HARMONYOS_SIGNING_PROFILE,
  QT_HARMONYOS_SIGNING_STORE_FILE, QT_HARMONYOS_SIGNING_KEY_ALIAS,
  QT_HARMONYOS_SIGNING_KEY_PASSWORD, QT_HARMONYOS_SIGNING_STORE_PASSWORD,
  QT_HARMONYOS_SIGNING_PLAIN_KEY_PASSWORD, QT_HARMONYOS_SIGNING_PLAIN_STORE_PASSWORD
        Signing material. Either both hvigor-encrypted passwords or both plain
        passwords must be supplied; see packaging/harmony/harmony.env.example.
  SWP_HARMONYOS_*        CMake cache overrides (target archs, SDK versions,
                         ability orientation, package source directory)
  JOBS                   Parallel build jobs

Outputs (dist-dir):
  SWProgrammer-<version>-HarmonyOS-<arch>-<signed|unsigned>.hap  (build mode)
  generated DevEco project under <build-dir>/src/harmonyos-build-swprogrammer
  SHA256SUMS

Examples:
  scripts/build-harmony.sh --qt-prefix "$HOME/Qt/6.12.1/harmonyos_arm64_v8a" \
      --host-qt "$HOME/Qt/6.12.1/gcc_64" --release
  scripts/build-harmony.sh --project-only     # open the project in DevEco Studio
EOF
}

BUILD_TYPE="Debug"
ARCH="${SWP_HARMONYOS_TARGET_ARCHS:-}"
BUILD_DIR="${SWP_REPO_ROOT}/build/harmonyos"
DIST_DIR="${SWP_REPO_ROOT}/dist/harmony"
QT_PREFIX="${HARMONYOS_QT_ROOT:-}"
HOST_QT="${QT_HOST_PATH:-}"
HVIGOR="${QT_HARMONYOS_HVIGOR:-${HARMONYOS_HVIGOR:-}}"
PROJECT_ONLY=0
REQUIRE_SIGN=0
DO_INSTALL=0
VERBOSE=0
SKIP_BUILD=0
CLEAN=0
EXTRA_CMAKE_ARGS_OPT=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --debug) BUILD_TYPE="Debug"; shift ;;
        --release) BUILD_TYPE="Release"; shift ;;
        --arch) ARCH="${2:?--arch needs a value}"; shift 2 ;;
        --arch=*) ARCH="${1#*=}"; shift ;;
        --build-dir) BUILD_DIR="${2:?--build-dir needs a value}"; shift 2 ;;
        --build-dir=*) BUILD_DIR="${1#*=}"; shift ;;
        --dist-dir) DIST_DIR="${2:?--dist-dir needs a value}"; shift 2 ;;
        --dist-dir=*) DIST_DIR="${1#*=}"; shift ;;
        --qt-prefix) QT_PREFIX="${2:?--qt-prefix needs a value}"; shift 2 ;;
        --qt-prefix=*) QT_PREFIX="${1#*=}"; shift ;;
        --host-qt) HOST_QT="${2:?--host-qt needs a value}"; shift 2 ;;
        --host-qt=*) HOST_QT="${1#*=}"; shift ;;
        --hvigor) HVIGOR="${2:?--hvigor needs a value}"; shift 2 ;;
        --hvigor=*) HVIGOR="${1#*=}"; shift ;;
        --project-only) PROJECT_ONLY=1; shift ;;
        --require-sign) REQUIRE_SIGN=1; shift ;;
        --install) DO_INSTALL=1; shift ;;
        --verbose) VERBOSE=1; shift ;;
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

if [[ -z "$QT_PREFIX" ]]; then
    if QT_PREFIX="$(swp_qt_prefix)"; then
        :
    else
        swp_die "no Qt for HarmonyOS kit given; pass --qt-prefix or set HARMONYOS_QT_ROOT/QT_ROOT"
    fi
fi
QT_PREFIX="$(swp_abspath "$QT_PREFIX")"
[[ -d "$QT_PREFIX" ]] || swp_die "Qt prefix does not exist: ${QT_PREFIX}"

QT_CMAKE="${QT_PREFIX}/bin/qt-cmake"
KIT_TOOLCHAIN="${QT_PREFIX}/lib/cmake/Qt6/qt.toolchain.cmake"
if [[ "$SKIP_BUILD" -eq 0 && ! -x "$QT_CMAKE" && ! -f "$KIT_TOOLCHAIN" ]]; then
    swp_die "Qt kit '${QT_PREFIX}' does not look like a Qt for HarmonyOS kit (no bin/qt-cmake or Qt6/qt.toolchain.cmake)"
fi

if [[ -n "$HOST_QT" ]]; then
    HOST_QT="$(swp_abspath "$HOST_QT")"
    [[ -d "$HOST_QT" ]] || swp_die "host Qt prefix does not exist: ${HOST_QT}"
    export QT_HOST_PATH="$HOST_QT"
fi

# Locate harmonydeployqt: kit bin, host Qt bin, or PATH.
HARMONYDEPLOYQT=""
for candidate in \
    "${QT_PREFIX}/bin/harmonydeployqt" \
    "${HOST_QT:+${HOST_QT}/bin/harmonydeployqt}" \
    "$(command -v harmonydeployqt 2>/dev/null || true)"; do
    if [[ -n "$candidate" && -x "$candidate" ]]; then
        HARMONYDEPLOYQT="$candidate"
        break
    fi
done
if [[ -z "$HARMONYDEPLOYQT" && "$PROJECT_ONLY" -eq 0 ]]; then
    swp_warn "harmonydeployqt not found in the kit, host Qt, or PATH; attempting to continue anyway"
fi

# hvigor is needed for actual HAP builds (not for --project-only).
if [[ "$PROJECT_ONLY" -eq 0 && -z "$HVIGOR" ]]; then
    for candidate in \
        "${QT_PREFIX}/bin/hvigorw" \
        "${HOST_QT:+${HOST_QT}/bin/hvigorw}" \
        "$(command -v hvigorw 2>/dev/null || true)"; do
        if [[ -n "$candidate" && -x "$candidate" ]]; then
            HVIGOR="$candidate"
            break
        fi
    done
fi
if [[ "$PROJECT_ONLY" -eq 0 && -z "$HVIGOR" ]]; then
    swp_warn "hvigorw not found (QT_HARMONYOS_HVIGOR/HARMONYOS_HVIGOR not set, not on PATH)."
    swp_warn "harmonydeployqt will try to auto-detect hvigorw inside the generated project;"
    swp_warn "pass --hvigor <path> or --project-only if that fails."
fi
if [[ -n "$HVIGOR" && ! -x "$HVIGOR" ]]; then
    swp_die "hvigor executable not found or not executable: ${HVIGOR}"
fi

# ---------------------------------------------------------------------------
# Validate signing environment (never print values)
# ---------------------------------------------------------------------------
SIGN_ENABLED=0
SIGN_ANY=0
for var in QT_HARMONYOS_SIGNING_CERT_PATH QT_HARMONYOS_SIGNING_PROFILE \
           QT_HARMONYOS_SIGNING_STORE_FILE QT_HARMONYOS_SIGNING_KEY_ALIAS \
           QT_HARMONYOS_SIGNING_KEY_PASSWORD QT_HARMONYOS_SIGNING_STORE_PASSWORD \
           QT_HARMONYOS_SIGNING_PLAIN_KEY_PASSWORD QT_HARMONYOS_SIGNING_PLAIN_STORE_PASSWORD; do
    if [[ -n "${!var:-}" ]]; then
        SIGN_ANY=1
    fi
done
if [[ "$SIGN_ANY" -eq 1 ]]; then
    missing=()
    for var in QT_HARMONYOS_SIGNING_CERT_PATH QT_HARMONYOS_SIGNING_PROFILE \
               QT_HARMONYOS_SIGNING_STORE_FILE QT_HARMONYOS_SIGNING_KEY_ALIAS; do
        if [[ -z "${!var:-}" ]]; then
            missing+=("$var")
        fi
    done
    if [[ ${#missing[@]} -gt 0 ]]; then
        swp_die "incomplete harmony signing environment; missing: ${missing[*]}"
    fi
    for var in QT_HARMONYOS_SIGNING_CERT_PATH QT_HARMONYOS_SIGNING_PROFILE QT_HARMONYOS_SIGNING_STORE_FILE; do
        [[ -f "${!var}" ]] || swp_die "${var} points to a missing file: ${!var}"
    done
    enc_key="${QT_HARMONYOS_SIGNING_KEY_PASSWORD:-}"
    enc_store="${QT_HARMONYOS_SIGNING_STORE_PASSWORD:-}"
    plain_key="${QT_HARMONYOS_SIGNING_PLAIN_KEY_PASSWORD:-}"
    plain_store="${QT_HARMONYOS_SIGNING_PLAIN_STORE_PASSWORD:-}"
    if [[ -n "$enc_key" || -n "$enc_store" ]] && [[ -n "$plain_key" || -n "$plain_store" ]]; then
        swp_die "provide either hvigor-encrypted signing passwords or plain passwords, not both"
    fi
    if [[ -n "$enc_key" || -n "$enc_store" ]]; then
        [[ -n "$enc_key" && -n "$enc_store" ]] || swp_die "both QT_HARMONYOS_SIGNING_KEY_PASSWORD and QT_HARMONYOS_SIGNING_STORE_PASSWORD are required"
    elif [[ -n "$plain_key" || -n "$plain_store" ]]; then
        [[ -n "$plain_key" && -n "$plain_store" ]] || swp_die "both QT_HARMONYOS_SIGNING_PLAIN_KEY_PASSWORD and QT_HARMONYOS_SIGNING_PLAIN_STORE_PASSWORD are required"
    else
        swp_die "harmony signing variables are set but no password pair was supplied (encrypted or plain)"
    fi
    SIGN_ENABLED=1
    swp_log "signing enabled: certificate/profile/keystore supplied via QT_HARMONYOS_SIGNING_* (values not printed)"
elif [[ "$REQUIRE_SIGN" -eq 1 ]]; then
    swp_die "--require-sign was given but QT_HARMONYOS_SIGNING_* variables are not set"
else
    swp_warn "no QT_HARMONYOS_SIGNING_* variables set; harmonydeployqt will leave the HAP unsigned"
fi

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
# Configure and build the application library
# ---------------------------------------------------------------------------
if [[ "$SKIP_BUILD" -eq 0 ]]; then
    CONFIGURE_ARGS=(
        "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}"
        "-DSWP_BUILD_TESTS=OFF"
    )
    if [[ -n "$HOST_QT" ]]; then
        CONFIGURE_ARGS+=("-DQT_HOST_PATH=${HOST_QT}")
    fi
    if [[ -n "$ARCH" ]]; then
        CONFIGURE_ARGS+=("-DSWP_HARMONYOS_TARGET_ARCHS=${ARCH}")
    fi
    # Forward SWP_HARMONYOS_* cache overrides from the environment.
    for var in SWP_HARMONYOS_COMPATIBLE_SDK_VERSION SWP_HARMONYOS_TARGET_SDK_VERSION \
               SWP_HARMONYOS_COMPILE_SDK_VERSION SWP_HARMONYOS_ABILITY_ORIENTATION \
               SWP_HARMONYOS_PACKAGE_SOURCE_DIR SWP_HARMONYOS_APP_ICON \
               SWP_HARMONYOS_MODULE_DEVICE_TYPES SWP_HARMONYOS_VERSION_CODE; do
        if [[ -n "${!var:-}" ]]; then
            CONFIGURE_ARGS+=("-D${var}=${!var}")
        fi
    done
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

    swp_log "configuring ${BUILD_DIR} (${BUILD_TYPE}, arch=${ARCH:-from Qt toolchain})"
    if [[ -x "$QT_CMAKE" ]]; then
        swp_configure "$QT_CMAKE" "$BUILD_DIR" "${CONFIGURE_ARGS[@]}"
    else
        swp_configure "$CMAKE_BIN" "$BUILD_DIR" \
            "-DCMAKE_TOOLCHAIN_FILE=${KIT_TOOLCHAIN}" "${CONFIGURE_ARGS[@]}"
    fi

    swp_log "building application library target 'swprogrammer'"
    swp_build "$BUILD_DIR" swprogrammer
else
    swp_log "reusing existing build in ${BUILD_DIR}"
fi

CONFIG_FILE="${BUILD_DIR}/src/swprogrammer-harmony-deployment-settings.json"
[[ -f "$CONFIG_FILE" ]] || swp_die "HarmonyOS deployment settings not found: ${CONFIG_FILE} (configure first with the HarmonyOS kit)"
swp_log "deployment settings: ${CONFIG_FILE}"

# deployment settings contains the output directory chosen by Qt's finalizer.
OUT_DIR="$(python3 - "$CONFIG_FILE" <<'PY' 2>/dev/null || true
import json, sys
try:
    with open(sys.argv[1], encoding="utf-8") as fh:
        print(json.load(fh).get("harmonyos-build-directory", ""))
except Exception:
    pass
PY
)"
if [[ -z "$OUT_DIR" ]]; then
    OUT_DIR="${BUILD_DIR}/src/harmonyos-build-swprogrammer"
    swp_warn "could not read harmonyos-build-directory from settings; assuming ${OUT_DIR}"
fi

# Determine the target architecture(s) for verification and artifact naming:
# explicit --arch / SWP_HARMONYOS_TARGET_ARCHS, otherwise what Qt recorded in
# the deployment settings.
if [[ -z "$ARCH" ]]; then
    ARCH="$(python3 - "$CONFIG_FILE" <<'PY' 2>/dev/null || true
import json, sys
try:
    with open(sys.argv[1], encoding="utf-8") as fh:
        data = json.load(fh)
    archs = data.get("harmonyos-target-arch") or []
    if isinstance(archs, str):
        archs = [archs]
    print("+".join(a for a in archs if a))
except Exception:
    pass
PY
)"
fi
if [[ -z "$ARCH" ]]; then
    ARCH="arm64-v8a"
fi
ARCH_FIRST="${ARCH%%;*}"
ARCH_FIRST="${ARCH_FIRST%%+*}"

# ---------------------------------------------------------------------------
# Run harmonydeployqt (generate project and optionally build the HAP)
# ---------------------------------------------------------------------------
if [[ -z "$HARMONYDEPLOYQT" ]]; then
    HARMONYDEPLOYQT="$(command -v harmonydeployqt 2>/dev/null || true)"
fi
[[ -n "$HARMONYDEPLOYQT" ]] || swp_die "harmonydeployqt not found; pass --host-qt or add Qt's bin directory to PATH"

DEPLOY_ARGS=(--input "$CONFIG_FILE" --output "$OUT_DIR")
if [[ "$PROJECT_ONLY" -eq 1 ]]; then
    DEPLOY_ARGS+=(--no-build)
fi
if [[ "$BUILD_TYPE" == "Release" ]]; then
    DEPLOY_ARGS+=(--release)
fi
if [[ -n "$HVIGOR" ]]; then
    DEPLOY_ARGS+=(--hvigor "$HVIGOR")
fi
if [[ "$DO_INSTALL" -eq 1 ]]; then
    DEPLOY_ARGS+=(--install)
fi
if [[ "$VERBOSE" -eq 1 ]]; then
    DEPLOY_ARGS+=(--verbose)
fi
# Signing arguments are inherited from the QT_HARMONYOS_SIGNING_* environment
# variables by harmonydeployqt; nothing secret is put on the command line.

swp_log "running harmonydeployqt (${PROJECT_ONLY:+project-only }${BUILD_TYPE}, output=${OUT_DIR})"
if ! "$HARMONYDEPLOYQT" "${DEPLOY_ARGS[@]}"; then
    swp_die "harmonydeployqt failed. Check OHOS_SDK_ROOT, hvigorw (--hvigor), and signing variables. The generated project may be usable in DevEco Studio for diagnostics."
fi

# ---------------------------------------------------------------------------
# Verify the generated project metadata
# ---------------------------------------------------------------------------
swp_log "verifying generated HarmonyOS project metadata"
APP_JSON="${OUT_DIR}/AppScope/app.json5"
MODULE_JSON="${OUT_DIR}/entry/src/main/module.json5"
QT_CONSTANTS="${OUT_DIR}/entry/src/main/ets/common/QtAppConstants.ets"
BUILD_PROFILE="${OUT_DIR}/build-profile.json5"
ENTRY_PROFILE="${OUT_DIR}/entry/build-profile.json5"

verify_failures=0
check_contains() {
    local file="$1" needle="$2" label="$3"
    if [[ ! -f "$file" ]]; then
        swp_warn "verification: missing ${file} (${label})"
        verify_failures=$((verify_failures + 1))
        return
    fi
    if grep -qF -- "$needle" "$file"; then
        swp_log "  ok: ${label}"
    else
        swp_warn "verification: ${label}: '${needle}' not found in ${file}"
        verify_failures=$((verify_failures + 1))
    fi
}

# Bundle name defaults to io.swprogrammer.app (SWP_APP_ID); allow overrides via
# SWP_APP_ID in the environment for the verification step.
EXPECTED_BUNDLE="${SWP_APP_ID:-io.swprogrammer.app}"
check_contains "$APP_JSON" "\"bundleName\": \"${EXPECTED_BUNDLE}\"" "app.json5 bundleName=${EXPECTED_BUNDLE}"
check_contains "$MODULE_JSON" "QAbility" "module.json5 declares the QAbility entry"
check_contains "$MODULE_JSON" "deviceTypes" "module.json5 declares deviceTypes"
check_contains "$QT_CONSTANTS" "libswprogrammer.so" "QtAppConstants.ets loads libswprogrammer.so"
check_contains "$BUILD_PROFILE" "compatibleSdkVersion" "build-profile.json5 has compatibleSdkVersion"
if [[ -f "$ENTRY_PROFILE" ]] && ! grep -qF "$ARCH_FIRST" "$ENTRY_PROFILE"; then
    swp_warn "verification: ABI '${ARCH_FIRST}' not found in ${ENTRY_PROFILE} abiFilters"
    verify_failures=$((verify_failures + 1))
else
    swp_log "  ok: entry/build-profile.json5 references ABI ${ARCH_FIRST}"
fi

# Icon check: harmonydeployqt copies the app icon into AppScope and entry media
# directories and references it as $media:<sanitized-stem>.
ICON_PATH="${SWP_HARMONYOS_APP_ICON:-${SWP_REPO_ROOT}/resources/icons/harmony/icon.png}"
if [[ -f "$ICON_PATH" ]]; then
    icon_base="$(basename "$ICON_PATH")"
    icon_stem="${icon_base%.*}"
    icon_ext="${icon_base##*.}"
    icon_stem="$(printf '%s' "$icon_stem" | sed 's/[^A-Za-z0-9_]/_/g')"
    icon_dest_name="${icon_stem}.${icon_ext}"
    if [[ -f "${OUT_DIR}/AppScope/resources/base/media/${icon_dest_name}" && -f "${OUT_DIR}/entry/src/main/resources/base/media/${icon_dest_name}" ]]; then
        swp_log "  ok: icon ${icon_dest_name} copied to AppScope and entry media"
    else
        swp_warn "verification: expected icon ${icon_dest_name} in AppScope/entry media directories"
        verify_failures=$((verify_failures + 1))
    fi
    check_contains "$APP_JSON" "\$media:${icon_stem}" "app.json5 references \$media:${icon_stem}"
else
    swp_log "  info: no icon at ${ICON_PATH}; skipping icon verification"
fi

if [[ "$verify_failures" -gt 0 ]]; then
    swp_warn "${verify_failures} verification check(s) failed; inspect the generated project at ${OUT_DIR}"
    if [[ "$PROJECT_ONLY" -eq 0 ]]; then
        swp_die "generated HAP metadata does not match SWProgrammer packaging expectations"
    fi
fi

# ---------------------------------------------------------------------------
# Collect artifacts
# ---------------------------------------------------------------------------
ARTIFACTS=()
HAP_DIR="${OUT_DIR}/entry/build/default/outputs/default"
if [[ "$PROJECT_ONLY" -eq 1 ]]; then
    swp_log "project generated (no HAP built because --project-only was used): ${OUT_DIR}"
    swp_log "open ${OUT_DIR} in DevEco Studio, or re-run without --project-only to build the HAP."
else
    [[ -d "$HAP_DIR" ]] || swp_die "HAP output directory not found: ${HAP_DIR}"
    HAP_SRC=""
    if [[ "$SIGN_ENABLED" -eq 1 && -f "${HAP_DIR}/entry-default-signed.hap" ]]; then
        HAP_SRC="${HAP_DIR}/entry-default-signed.hap"
        SIGN_LABEL="signed"
    elif [[ -f "${HAP_DIR}/entry-default-unsigned.hap" ]]; then
        HAP_SRC="${HAP_DIR}/entry-default-unsigned.hap"
        SIGN_LABEL="unsigned"
    else
        HAP_SRC="$(find "$HAP_DIR" -maxdepth 1 -type f -name '*.hap' | sort | tail -n 1 || true)"
        if [[ -n "$HAP_SRC" ]]; then
            case "$HAP_SRC" in
                *-signed.hap) SIGN_LABEL="signed" ;;
                *) SIGN_LABEL="unsigned" ;;
            esac
        fi
    fi
    [[ -n "$HAP_SRC" && -f "$HAP_SRC" ]] || swp_die "no .hap found under ${HAP_DIR}"
    ARCH_LABEL="$(printf '%s' "$ARCH" | sed 's/[^A-Za-z0-9._+-]/_/g')"
    HAP_DST="${DIST_DIR}/SWProgrammer-${VERSION}-HarmonyOS-${ARCH_LABEL}-${SIGN_LABEL}.hap"
    cp -f "$HAP_SRC" "$HAP_DST"
    ARTIFACTS+=("$HAP_DST")
    swp_log "HAP: ${HAP_DST} (${SIGN_LABEL})"
    if [[ "$SIGN_ENABLED" -eq 0 ]]; then
        swp_warn "HAP is unsigned; register a signing configuration (QT_HARMONYOS_SIGNING_*) before installing on a device."
    fi
    swp_log "generated DevEco Studio project: ${OUT_DIR}"
fi

if [[ ${#ARTIFACTS[@]} -gt 0 ]]; then
    (
        cd "$DIST_DIR"
        swp_write_checksums "SHA256SUMS" "${ARTIFACTS[@]}"
    )
    for artifact in "${ARTIFACTS[@]}"; do
        swp_log "artifact: ${artifact} ($(ls -lh "$artifact" | awk '{print $5}'))"
    done
    swp_log "checksums: ${DIST_DIR}/SHA256SUMS"
fi

swp_log "capability note: HarmonyOS builds have no serial, UF2 volume or OpenOCD access;"
swp_log "the simulator and firmware inspection work, with firmware imported through the system file picker."
