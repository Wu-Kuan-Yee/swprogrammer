#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
#
# build-android.sh - configure, build and package SWProgrammer for Android.
#
# Requires a Qt for Android kit (arm64-v8a is the primary target), the Android
# SDK, the matching NDK and a JDK. Qt 6.12 expects JDK 21, NDK r30 and Gradle
# 9.x; Qt 6.8 expects JDK 17, NDK 26.1.10909125 and API 35. The script does not
# download any of these; point it at an existing installation.

set -euo pipefail

. "$(dirname "$0")/lib/common.sh"
SWP_LOG_TAG="build-android"

usage() {
    cat <<'EOF'
Usage: scripts/build-android.sh [options]

Build an Android APK or AAB for SWProgrammer using a Qt for Android kit.

Options:
  --debug                Build a debug APK (default; debug-signed by Gradle)
  --release              Build a release package (unsigned unless keystore
                         variables are set)
  --aab                  Build an Android App Bundle instead of an APK
  --build-dir DIR        Build directory (default: build/android)
  --dist-dir DIR         Artifact directory (default: dist/android)
  --qt-prefix DIR        Qt for Android kit prefix, e.g.
                         .../6.12.1/android_arm64_v8a (default: $ANDROID_QT_ROOT,
                         $QT_ROOT, $QT_ROOT_DIR, $QTDIR)
  --host-qt DIR          Host Qt prefix for host tools (default: $QT_HOST_PATH)
  --toolchain-file FILE  Use this CMake toolchain file with plain cmake instead
                         of the kit's qt-cmake wrapper
  --abis LIST            Semicolon-separated ABIs, e.g. "arm64-v8a;x86_64"
                         (passed as QT_ANDROID_ABIS)
  --all-abis             Let Qt detect every ABI kit under the same Qt version
                         (QT_ANDROID_BUILD_ALL_ABIS=ON)
  --skip-build           Reuse an existing build directory
  --clean                Remove the build directory before configuring
  --extra-cmake-args ARG Extra arguments for CMake (single quoted string)
  -h, --help             Show this help

Environment:
  ANDROID_QT_ROOT / QT_ROOT / QT_ROOT_DIR / QTDIR
        Qt for Android kit prefix (e.g. <qt>/android_arm64_v8a)
  QT_HOST_PATH
        Host Qt prefix (needed when the Android kit does not bundle host tools)
  ANDROID_SDK_ROOT / ANDROID_HOME
        Android SDK root (command-line tools, platforms, build-tools)
  ANDROID_NDK_ROOT / ANDROID_NDK_HOME
        Android NDK matching the Qt kit
  JAVA_HOME
        JDK 17 (Qt 6.8) or JDK 21 (Qt 6.12)
  QT_ANDROID_KEYSTORE_PATH, QT_ANDROID_KEYSTORE_ALIAS,
  QT_ANDROID_KEYSTORE_STORE_PASS, QT_ANDROID_KEYSTORE_KEY_PASS
        Release signing material. If PATH and ALIAS are set, signing is enabled
        automatically (STORE_PASS required; KEY_PASS defaults to STORE_PASS).
  GRADLE_USER_HOME
        Writable Gradle cache directory (default: ~/.gradle)
  JOBS  Parallel build jobs
  ANDROID_ABIS, ANDROID_ALL_ABIS, ANDROID_QT_ROOT, ANDROID_HOST_QT
        Defaults for the matching options

Outputs (dist-dir):
  SWProgrammer-<version>-Android-<abi>-<debug|release>[-unsigned].apk
  or ...-<release|debug>.aab, plus SHA256SUMS

Examples:
  scripts/build-android.sh --debug
  scripts/build-android.sh --release --qt-prefix "$HOME/Qt/6.12.1/android_arm64_v8a"
  QT_ANDROID_KEYSTORE_PATH=~/keys/release.jks QT_ANDROID_KEYSTORE_ALIAS=swprogrammer \
    QT_ANDROID_KEYSTORE_STORE_PASS=... scripts/build-android.sh --release
EOF
}

BUILD_TYPE="Debug"
PACKAGE_KIND="apk"
BUILD_DIR="${SWP_REPO_ROOT}/build/android"
DIST_DIR="${SWP_REPO_ROOT}/dist/android"
QT_PREFIX="${ANDROID_QT_ROOT:-}"
HOST_QT="${QT_HOST_PATH:-${ANDROID_HOST_QT:-}}"
TOOLCHAIN_FILE="${QT_TOOLCHAIN_FILE:-}"
ABIS="${ANDROID_ABIS:-}"
ALL_ABIS="${ANDROID_ALL_ABIS:-0}"
SKIP_BUILD=0
CLEAN=0
EXTRA_CMAKE_ARGS_OPT=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --debug) BUILD_TYPE="Debug"; shift ;;
        --release) BUILD_TYPE="Release"; shift ;;
        --aab) PACKAGE_KIND="aab"; shift ;;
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
        --abis) ABIS="${2:?--abis needs a value}"; shift 2 ;;
        --abis=*) ABIS="${1#*=}"; shift ;;
        --all-abis) ALL_ABIS=1; shift ;;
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
swp_require unzip "needed to inspect the APK"

if [[ -z "$QT_PREFIX" ]]; then
    if QT_PREFIX="$(swp_qt_prefix)"; then
        :
    else
        swp_die "no Qt for Android kit given; pass --qt-prefix or set ANDROID_QT_ROOT/QT_ROOT"
    fi
fi
QT_PREFIX="$(swp_abspath "$QT_PREFIX")"
[[ -d "$QT_PREFIX" ]] || swp_die "Qt prefix does not exist: ${QT_PREFIX}"

# Resolve the kit's CMake entry point: prefer qt-cmake, then a toolchain file.
QT_CMAKE="${QT_PREFIX}/bin/qt-cmake"
KIT_TOOLCHAIN="${QT_PREFIX}/lib/cmake/Qt6/qt.toolchain.cmake"
if [[ -z "$TOOLCHAIN_FILE" && -f "$KIT_TOOLCHAIN" ]]; then
    TOOLCHAIN_FILE="$KIT_TOOLCHAIN"
fi
if [[ "$SKIP_BUILD" -eq 0 && ! -x "$QT_CMAKE" && -z "$TOOLCHAIN_FILE" ]]; then
    swp_die "Qt kit '${QT_PREFIX}' has neither bin/qt-cmake nor lib/cmake/Qt6/qt.toolchain.cmake; is this a Qt for Android kit?"
fi

# Android SDK / NDK / JDK environment.
if [[ -z "${ANDROID_SDK_ROOT:-}" && -n "${ANDROID_HOME:-}" ]]; then
    ANDROID_SDK_ROOT="$ANDROID_HOME"
fi
if [[ -z "${ANDROID_NDK_ROOT:-}" && -n "${ANDROID_NDK_HOME:-}" ]]; then
    ANDROID_NDK_ROOT="$ANDROID_NDK_HOME"
fi
if [[ -z "${ANDROID_SDK_ROOT:-}" ]]; then
    swp_die "ANDROID_SDK_ROOT (or ANDROID_HOME) is not set; point it at your Android SDK"
fi
[[ -d "$ANDROID_SDK_ROOT" ]] || swp_die "Android SDK not found: ${ANDROID_SDK_ROOT}"
if [[ -z "${ANDROID_NDK_ROOT:-}" ]]; then
    swp_die "ANDROID_NDK_ROOT (or ANDROID_NDK_HOME) is not set; point it at the NDK matching the Qt kit"
fi
[[ -d "$ANDROID_NDK_ROOT" ]] || swp_die "Android NDK not found: ${ANDROID_NDK_ROOT}"
export ANDROID_SDK_ROOT ANDROID_NDK_ROOT
export ANDROID_HOME="${ANDROID_SDK_ROOT}"
export ANDROID_NDK_HOME="${ANDROID_NDK_ROOT}"

if [[ -n "$HOST_QT" ]]; then
    HOST_QT="$(swp_abspath "$HOST_QT")"
    [[ -d "$HOST_QT" ]] || swp_die "host Qt prefix does not exist: ${HOST_QT}"
    export QT_HOST_PATH="$HOST_QT"
fi

if [[ -z "${JAVA_HOME:-}" ]]; then
    if swp_have java; then
        swp_warn "JAVA_HOME is not set; Gradle will use 'java' from PATH ($(command -v java))"
    else
        swp_die "JAVA_HOME is not set and no 'java' was found on PATH; install a JDK (17 for Qt 6.8, 21 for Qt 6.12)"
    fi
fi

# Gradle writes caches to GRADLE_USER_HOME (default ~/.gradle). Warn early when
# that directory is not writable (sandboxes / locked-down CI agents).
GRADLE_HOME_EFFECTIVE="${GRADLE_USER_HOME:-${HOME:-}/.gradle}"
if [[ -n "$GRADLE_HOME_EFFECTIVE" ]]; then
    if ! mkdir -p "$GRADLE_HOME_EFFECTIVE" 2>/dev/null || [[ ! -w "$GRADLE_HOME_EFFECTIVE" ]]; then
        swp_warn "Gradle cache directory '${GRADLE_HOME_EFFECTIVE}' is not writable;"
        swp_warn "set GRADLE_USER_HOME to a writable path or the Gradle build will fail."
    fi
fi

# Signing: enabled automatically when keystore path and alias are provided.
SIGN_ENABLED=0
KS_PATH="${QT_ANDROID_KEYSTORE_PATH:-}"
KS_ALIAS="${QT_ANDROID_KEYSTORE_ALIAS:-}"
KS_STORE_PASS="${QT_ANDROID_KEYSTORE_STORE_PASS:-}"
if [[ -n "$KS_PATH" || -n "$KS_ALIAS" || -n "$KS_STORE_PASS" ]]; then
    [[ -n "$KS_PATH" ]] || swp_die "QT_ANDROID_KEYSTORE_PATH is missing while other signing variables are set"
    [[ -n "$KS_ALIAS" ]] || swp_die "QT_ANDROID_KEYSTORE_ALIAS is missing while other signing variables are set"
    [[ -n "$KS_STORE_PASS" ]] || swp_die "QT_ANDROID_KEYSTORE_STORE_PASS is missing while other signing variables are set"
    [[ -f "$KS_PATH" ]] || swp_die "keystore file not found: ${KS_PATH}"
    SIGN_ENABLED=1
fi
if [[ "$BUILD_TYPE" == "Release" && "$SIGN_ENABLED" -eq 0 ]]; then
    swp_warn "building a release package without signing variables; the result will be UNSIGNED"
    swp_warn "and must be signed before distribution (set QT_ANDROID_KEYSTORE_* to sign)."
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
# Configure and build
# ---------------------------------------------------------------------------
if [[ "$SKIP_BUILD" -eq 0 ]]; then
    CONFIGURE_ARGS=(
        "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}"
        "-DSWP_BUILD_TESTS=OFF"
        "-DANDROID_SDK_ROOT=${ANDROID_SDK_ROOT}"
        "-DANDROID_NDK_ROOT=${ANDROID_NDK_ROOT}"
        "-DQT_ANDROID_DEPLOYMENT_TYPE=${BUILD_TYPE}"
    )
    if [[ -n "$HOST_QT" ]]; then
        CONFIGURE_ARGS+=("-DQT_HOST_PATH=${HOST_QT}")
    fi
    if [[ -n "$ABIS" ]]; then
        CONFIGURE_ARGS+=("-DQT_ANDROID_ABIS=${ABIS}")
    fi
    if [[ "$ALL_ABIS" == "1" ]]; then
        CONFIGURE_ARGS+=("-DQT_ANDROID_BUILD_ALL_ABIS=ON")
    fi
    if [[ "$SIGN_ENABLED" -eq 1 ]]; then
        if [[ "$PACKAGE_KIND" == "aab" ]]; then
            CONFIGURE_ARGS+=("-DQT_ANDROID_SIGN_AAB=ON")
        else
            CONFIGURE_ARGS+=("-DQT_ANDROID_SIGN_APK=ON")
        fi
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

    swp_log "configuring ${BUILD_DIR} (${BUILD_TYPE})"
    if [[ -x "$QT_CMAKE" && -z "${QT_TOOLCHAIN_FILE:-}" ]]; then
        swp_configure "$QT_CMAKE" "$BUILD_DIR" "${CONFIGURE_ARGS[@]}"
    else
        swp_configure "$CMAKE_BIN" "$BUILD_DIR" \
            "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}" "${CONFIGURE_ARGS[@]}"
    fi

    if [[ "$PACKAGE_KIND" == "aab" ]]; then
        BUILD_TARGET="aab"
    else
        BUILD_TARGET="apk"
    fi
    swp_log "building target '${BUILD_TARGET}' (this runs androiddeployqt and Gradle)"
    swp_build "$BUILD_DIR" "$BUILD_TARGET"
else
    swp_log "reusing existing build in ${BUILD_DIR}"
fi

# ---------------------------------------------------------------------------
# Locate and copy the artifact
# ---------------------------------------------------------------------------
ANDROID_BUILD_DIR="${BUILD_DIR}/src/android-build"
[[ -d "$ANDROID_BUILD_DIR" ]] || swp_die "Android build output directory not found: ${ANDROID_BUILD_DIR} (build first)"

# Label used in artifact names: derive from explicit ABIs, otherwise from the
# Qt kit directory name (android_arm64_v8a -> arm64-v8a).
if [[ -n "$ABIS" ]]; then
    ABI_LABEL="$(printf '%s' "$ABIS" | tr ';' '+' | tr -d ' ')"
elif [[ "$ALL_ABIS" == "1" ]]; then
    ABI_LABEL="multi"
else
    KIT_BASE="$(basename "$QT_PREFIX")"
    ABI_LABEL="${KIT_BASE#android_}"
    ABI_LABEL="$(printf '%s' "$ABI_LABEL" | tr '_' '-')"
    if [[ -z "$ABI_LABEL" || "$ABI_LABEL" == "$KIT_BASE" ]]; then
        ABI_LABEL="$(swp_arch_name)"
    fi
fi

ARTIFACTS=()
if [[ "$PACKAGE_KIND" == "aab" ]]; then
    AAB_SRC="$(find "$ANDROID_BUILD_DIR/build/outputs/bundle" -type f -name '*.aab' 2>/dev/null | sort | tail -n 1 || true)"
    [[ -n "$AAB_SRC" ]] || swp_die "no .aab found under ${ANDROID_BUILD_DIR}/build/outputs/bundle (see build log above)"
    AAB_DST="${DIST_DIR}/SWProgrammer-${VERSION}-Android-${ABI_LABEL}-$(swp_lower "$BUILD_TYPE").aab"
    cp -f "$AAB_SRC" "$AAB_DST"
    ARTIFACTS+=("$AAB_DST")
    swp_log "AAB: ${AAB_DST}"
else
    APK_SRC="${ANDROID_BUILD_DIR}/swprogrammer.apk"
    if [[ ! -f "$APK_SRC" ]]; then
        APK_SRC="$(find "$ANDROID_BUILD_DIR" -type f -name '*.apk' 2>/dev/null | sort | tail -n 1 || true)"
    fi
    [[ -n "$APK_SRC" && -f "$APK_SRC" ]] || swp_die "no .apk found under ${ANDROID_BUILD_DIR} (see build log above)"

    if [[ "$SIGN_ENABLED" -eq 1 ]]; then
        SIGN_LABEL="signed"
    elif [[ "$BUILD_TYPE" == "Release" ]]; then
        SIGN_LABEL="unsigned"
    else
        SIGN_LABEL="debug"
    fi
    APK_DST="${DIST_DIR}/SWProgrammer-${VERSION}-Android-${ABI_LABEL}-$(swp_lower "$BUILD_TYPE")-${SIGN_LABEL}.apk"
    cp -f "$APK_SRC" "$APK_DST"
    ARTIFACTS+=("$APK_DST")
    swp_log "APK: ${APK_DST}"

    # Inspect the APK: native library ABI(s) and manifest metadata.
    swp_log "APK contents (native libraries):"
    unzip -l "$APK_DST" 2>/dev/null | awk '/lib\/.*\.so$/ {print "    " $4}' | sort -u | head -n 20 || true

    AAPT2=""
    for candidate in "${ANDROID_SDK_ROOT}"/build-tools/*/aapt2; do
        if [[ -x "$candidate" ]]; then
            AAPT2="$candidate"
            break
        fi
    done
    if [[ -z "$AAPT2" ]] && swp_have aapt2; then
        AAPT2="$(command -v aapt2)"
    fi
    if [[ -n "$AAPT2" ]]; then
        BADGING="$("$AAPT2" dump badging "$APK_DST" 2>/dev/null || true)"
        if [[ -n "$BADGING" ]]; then
            printf '%s\n' "$BADGING" \
                | grep -E "^(package|sdkVersion|targetSdkVersion|uses-feature|uses-permission):?" \
                | sed 's/^/    /' || true
            printf '%s\n' "$BADGING" | grep -m1 '^application-label:' | sed 's/^/    /' || true
            EXPECTED_PACKAGE="$(printf '%s\n' "$BADGING" | sed -n "s/^package: name='\([^']*\)'.*/\1/p" | head -n 1)"
            # AndroidX/AGP adds a self-defined signature permission
            # (<package>.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION) to the merged
            # manifest. It is scoped to the app and is not a platform permission;
            # anything else (android.permission.*, third-party) is unexpected.
            EXTERNAL_PERMS="$(printf '%s\n' "$BADGING" | grep '^uses-permission' \
                | grep -vF "name='${EXPECTED_PACKAGE}." || true)"
            SELF_PERMS="$(printf '%s\n' "$BADGING" | grep '^uses-permission' \
                | grep -F "name='${EXPECTED_PACKAGE}." || true)"
            if [[ -n "$EXTERNAL_PERMS" ]]; then
                swp_warn "APK declares permissions outside the app namespace (expected none):"
                printf '%s\n' "$EXTERNAL_PERMS" | sed 's/^/    /' >&2
            elif [[ -n "$SELF_PERMS" ]]; then
                swp_log "only app-scoped signature permission present (AndroidX dynamic receiver):"
                printf '%s\n' "$SELF_PERMS" | sed 's/^/    /'
            else
                swp_log "merged manifest declares no uses-permission entries"
            fi
        fi
    else
        swp_log "aapt2 not found in the Android SDK; skipping APK badging check"
    fi
fi

# ---------------------------------------------------------------------------
# Checksums and summary
# ---------------------------------------------------------------------------
(
    cd "$DIST_DIR"
    swp_write_checksums "SHA256SUMS" "${ARTIFACTS[@]}"
)
for artifact in "${ARTIFACTS[@]}"; do
    swp_log "artifact: ${artifact} ($(ls -lh "$artifact" | awk '{print $5}'))"
done
swp_log "checksums: ${DIST_DIR}/SHA256SUMS"

if [[ "$BUILD_TYPE" == "Release" && "$SIGN_ENABLED" -eq 0 ]]; then
    swp_warn "release artifact is unsigned; sign it with apksigner before distributing."
fi
swp_log "capability note: the default Android build has no Qt SerialPort, UF2 volume access or OpenOCD;"
swp_log "the simulator and firmware inspection work on Android."
