#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
#
# build-ios.sh - configure, archive and export SWProgrammer for iOS/iPadOS.
#
# Modes:
#   unsigned   (default) Build an unsigned device archive (.xcarchive) with
#              code signing disabled. Useful for CI and for verifying the
#              compile/link/asset-catalog path without Apple credentials.
#              No IPA is produced: exporting an IPA requires signing.
#   ipa        Build a signed archive and export an IPA using automatic
#              signing (requires an Apple Developer team and Xcode account or
#              provisioning profiles) or a custom ExportOptions plist.
#   simulator  Build an iOS Simulator .app (Qt 6.x simulator libraries are
#              x86_64; on Apple Silicon this may need Rosetta and the universal
#              iOS platform component; see docs/packaging.md).
#
# Signing credentials never live in the repository. Automatic signing uses the
# Xcode account configured on the machine; manual signing can be supplied with
# IOS_EXPORT_OPTIONS (a complete ExportOptions.plist with provisioningProfiles)
# and IOS_XCODE_EXTRA_ARGS.

set -euo pipefail

. "$(dirname "$0")/lib/common.sh"
SWP_LOG_TAG="build-ios"

usage() {
    cat <<'EOF'
Usage: scripts/build-ios.sh [options]

Build and package SWProgrammer for iOS/iPadOS.

Options:
  --mode MODE             unsigned (default), ipa, or simulator
  --build-dir DIR         Build directory (default: build/ios)
  --dist-dir DIR          Artifact directory (default: dist/ios)
  --qt-prefix DIR         Qt for iOS prefix, e.g. .../6.12.1/ios
                          (default: $IOS_QT_ROOT, $QT_ROOT, $QT_ROOT_DIR, $QTDIR)
  --host-qt DIR           Host Qt prefix containing host tools such as
                          lrelease (default: $QT_HOST_PATH; passed to CMake so
                          translation catalogs are embedded for cross builds)
  --toolchain-file FILE   Use this CMake toolchain file with plain cmake
                          instead of the kit's qt-cmake wrapper
  --scheme NAME           Xcode scheme (default: swprogrammer; $IOS_SCHEME)
  --team-id TEAMID        Apple Developer team ID (default: $IOS_TEAM_ID)
  --export-method METHOD  IPA export method (default: release-testing;
                          $IOS_EXPORT_METHOD). Common values: debugging,
                          release-testing, app-store-connect, enterprise.
  --export-options FILE   Complete ExportOptions.plist (default: generate one
                          from packaging/ios/ExportOptions.plist)
  --deployment-target VER iOS deployment target (default: Qt's minimum;
                          passed as CMAKE_OSX_DEPLOYMENT_TARGET)
  --sim-archs ARCHS       Simulator architectures (default: x86_64)
  --allow-provisioning-updates
                          Pass -allowProvisioningUpdates to xcodebuild (requires
                          a signed-in Xcode account; useful on CI with secrets)
  --skip-build            Skip CMake configure; reuse the generated xcodeproj
  --clean                 Remove the build directory before configuring
  -h, --help              Show this help

Environment:
  IOS_QT_ROOT / QT_ROOT / QT_ROOT_DIR / QTDIR   Qt for iOS kit prefix
  QT_HOST_PATH                                    Host Qt prefix for cross-build tools (lrelease)
  IOS_TEAM_ID, IOS_EXPORT_METHOD, IOS_EXPORT_OPTIONS, IOS_SCHEME
  IOS_ALLOW_PROVISIONING_UPDATES=1
  IOS_SIM_ARCHS             Default simulator architectures (x86_64)
  IOS_XCODE_EXTRA_ARGS      Extra arguments passed to xcodebuild (word-split)
  JOBS                      Parallel build jobs

Artifacts (dist-dir):
  unsigned:  SWProgrammer-<version>-iOS-unsigned.xcarchive.zip
  ipa:       SWProgrammer-<version>-iOS.ipa
  simulator: SWProgrammer-<version>-iOS-simulator.zip
  SHA256SUMS

Examples:
  scripts/build-ios.sh                              # unsigned archive (CI)
  scripts/build-ios.sh --mode simulator
  scripts/build-ios.sh --mode ipa --team-id TEAMID1234 --export-method release-testing
EOF
}

MODE="unsigned"
BUILD_DIR="${SWP_REPO_ROOT}/build/ios"
DIST_DIR="${SWP_REPO_ROOT}/dist/ios"
QT_PREFIX="${IOS_QT_ROOT:-}"
HOST_QT="${QT_HOST_PATH:-}"
TOOLCHAIN_FILE="${QT_TOOLCHAIN_FILE:-}"
SCHEME="${IOS_SCHEME:-swprogrammer}"
TEAM_ID="${IOS_TEAM_ID:-}"
EXPORT_METHOD="${IOS_EXPORT_METHOD:-release-testing}"
EXPORT_OPTIONS="${IOS_EXPORT_OPTIONS:-}"
DEPLOYMENT_TARGET="${IOS_DEPLOYMENT_TARGET:-}"
SIM_ARCHS="${IOS_SIM_ARCHS:-x86_64}"
ALLOW_PROVISIONING_UPDATES="${IOS_ALLOW_PROVISIONING_UPDATES:-0}"
SKIP_BUILD=0
CLEAN=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --mode) MODE="${2:?--mode needs a value}"; shift 2 ;;
        --mode=*) MODE="${1#*=}"; shift ;;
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
        --scheme) SCHEME="${2:?--scheme needs a value}"; shift 2 ;;
        --scheme=*) SCHEME="${1#*=}"; shift ;;
        --team-id) TEAM_ID="${2:?--team-id needs a value}"; shift 2 ;;
        --team-id=*) TEAM_ID="${1#*=}"; shift ;;
        --export-method) EXPORT_METHOD="${2:?--export-method needs a value}"; shift 2 ;;
        --export-method=*) EXPORT_METHOD="${1#*=}"; shift ;;
        --export-options) EXPORT_OPTIONS="${2:?--export-options needs a value}"; shift 2 ;;
        --export-options=*) EXPORT_OPTIONS="${1#*=}"; shift ;;
        --deployment-target) DEPLOYMENT_TARGET="${2:?--deployment-target needs a value}"; shift 2 ;;
        --deployment-target=*) DEPLOYMENT_TARGET="${1#*=}"; shift ;;
        --sim-archs) SIM_ARCHS="${2:?--sim-archs needs a value}"; shift 2 ;;
        --sim-archs=*) SIM_ARCHS="${1#*=}"; shift ;;
        --allow-provisioning-updates) ALLOW_PROVISIONING_UPDATES=1; shift ;;
        --skip-build) SKIP_BUILD=1; shift ;;
        --clean) CLEAN=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) swp_die "unknown option: $1 (try --help)" ;;
    esac
done

case "$MODE" in
    unsigned|ipa|simulator) ;;
    *) swp_die "unsupported --mode '${MODE}' (use unsigned, ipa, or simulator)" ;;
esac

if [[ "$(uname -s)" != "Darwin" ]]; then
    swp_die "build-ios.sh must run on macOS with Xcode installed"
fi

CMAKE_BIN="${CMAKE:-cmake}"
XCODEBUILD="${XCODEBUILD:-xcodebuild}"
swp_require "$CMAKE_BIN" "install CMake or set CMAKE"
swp_require "$XCODEBUILD" "install Xcode and run xcode-select"
swp_require xcrun "install Xcode command line tools"
swp_require ditto "part of macOS"
swp_require plutil "part of macOS"

if [[ "$MODE" == "ipa" ]]; then
    if [[ -z "$TEAM_ID" && -z "$EXPORT_OPTIONS" ]]; then
        swp_die "IPA export needs --team-id (or IOS_TEAM_ID), or a complete --export-options plist"
    fi
    if [[ -n "$EXPORT_OPTIONS" && ! -f "$EXPORT_OPTIONS" ]]; then
        swp_die "export options plist not found: ${EXPORT_OPTIONS}"
    fi
fi

if [[ -z "$QT_PREFIX" ]]; then
    if QT_PREFIX="$(swp_qt_prefix)"; then
        :
    else
        swp_die "no Qt for iOS kit given; pass --qt-prefix or set IOS_QT_ROOT/QT_ROOT"
    fi
fi
QT_PREFIX="$(swp_abspath "$QT_PREFIX")"
[[ -d "$QT_PREFIX" ]] || swp_die "Qt prefix does not exist: ${QT_PREFIX}"
if [[ -n "$HOST_QT" ]]; then
    HOST_QT="$(swp_abspath "$HOST_QT")"
    [[ -d "$HOST_QT" ]] || swp_die "host Qt prefix does not exist: ${HOST_QT}"
    export QT_HOST_PATH="$HOST_QT"
fi

QT_CMAKE="${QT_PREFIX}/bin/qt-cmake"
KIT_TOOLCHAIN="${QT_PREFIX}/lib/cmake/Qt6/qt.toolchain.cmake"
if [[ -z "$TOOLCHAIN_FILE" && -f "$KIT_TOOLCHAIN" ]]; then
    TOOLCHAIN_FILE="$KIT_TOOLCHAIN"
fi
if [[ "$SKIP_BUILD" -eq 0 && ! -x "$QT_CMAKE" && -z "$TOOLCHAIN_FILE" ]]; then
    swp_die "Qt kit '${QT_PREFIX}' has neither bin/qt-cmake nor lib/cmake/Qt6/qt.toolchain.cmake; is this a Qt for iOS kit?"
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
# Configure with the Xcode generator (required for archives and asset catalogs)
# ---------------------------------------------------------------------------
if [[ "$SKIP_BUILD" -eq 0 ]]; then
    CONFIGURE_ARGS=(
        "-G" "Xcode"
        "-DCMAKE_BUILD_TYPE=Release"
        "-DSWP_BUILD_TESTS=OFF"
    )
    if [[ -n "$DEPLOYMENT_TARGET" ]]; then
        CONFIGURE_ARGS+=("-DCMAKE_OSX_DEPLOYMENT_TARGET=${DEPLOYMENT_TARGET}")
    fi
    if [[ -n "$HOST_QT" ]]; then
        CONFIGURE_ARGS+=("-DQT_HOST_PATH=${HOST_QT}")
    fi
    if [[ -n "${SWP_EXTRA_CMAKE_ARGS:-}" ]]; then
        # shellcheck disable=SC2206
        EXTRA_ARGS=(${SWP_EXTRA_CMAKE_ARGS})
        CONFIGURE_ARGS+=("${EXTRA_ARGS[@]}")
    fi
    swp_log "configuring ${BUILD_DIR} for iOS (Xcode generator)"
    if [[ -x "$QT_CMAKE" && -z "${QT_TOOLCHAIN_FILE:-}" ]]; then
        "$QT_CMAKE" -S "${SWP_REPO_ROOT}" -B "$BUILD_DIR" "${CONFIGURE_ARGS[@]}"
    else
        "$CMAKE_BIN" -S "${SWP_REPO_ROOT}" -B "$BUILD_DIR" \
            "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}" "${CONFIGURE_ARGS[@]}"
    fi
else
    swp_log "reusing existing Xcode project in ${BUILD_DIR}"
fi

PROJECT="$(find "$BUILD_DIR" -maxdepth 1 -type d -name '*.xcodeproj' | head -n 1 || true)"
[[ -n "$PROJECT" ]] || swp_die "no .xcodeproj found in ${BUILD_DIR}; configure first"
swp_log "Xcode project: ${PROJECT}"
swp_log "scheme: ${SCHEME}"
"$XCODEBUILD" -list -project "$PROJECT" | sed 's/^/    /'

DERIVED_DATA="${BUILD_DIR}/DerivedData"
XCODE_EXTRA_ARGS=()
if [[ -n "${IOS_XCODE_EXTRA_ARGS:-}" ]]; then
    # shellcheck disable=SC2206
    XCODE_EXTRA_ARGS=(${IOS_XCODE_EXTRA_ARGS})
fi

ARTIFACTS=()

case "$MODE" in
    simulator)
        # ------------------------------------------------------------------
        # Simulator build: .app for the iOS Simulator
        # ------------------------------------------------------------------
        SIM_DEST="generic/platform=iOS Simulator"
        swp_log "building simulator app (archs=${SIM_ARCHS})"
        "$XCODEBUILD" build \
            -project "$PROJECT" \
            -scheme "$SCHEME" \
            -configuration Release \
            -sdk iphonesimulator \
            -destination "$SIM_DEST" \
            -destination-timeout 1 \
            -derivedDataPath "$DERIVED_DATA" \
            ONLY_ACTIVE_ARCH=NO \
            ARCHS="${SIM_ARCHS}" \
            CODE_SIGNING_ALLOWED=NO \
            CODE_SIGNING_REQUIRED=NO \
            "${XCODE_EXTRA_ARGS[@]+"${XCODE_EXTRA_ARGS[@]}"}"

        SIM_APP="$(find "${DERIVED_DATA}/Build/Products" -maxdepth 2 -type d -name 'swprogrammer.app' 2>/dev/null | head -n 1 || true)"
        [[ -n "$SIM_APP" ]] || swp_die "simulator app bundle not found under ${DERIVED_DATA}/Build/Products"
        SIM_ZIP="${DIST_DIR}/SWProgrammer-${VERSION}-iOS-simulator.zip"
        rm -f "$SIM_ZIP"
        swp_log "zipping simulator app: ${SIM_ZIP}"
        ditto -c -k --keepParent "$SIM_APP" "$SIM_ZIP"
        ARTIFACTS+=("$SIM_ZIP")
        swp_log "run with: xcrun simctl install booted <unzipped swprogrammer.app>"
        ;;

    unsigned)
        # ------------------------------------------------------------------
        # Unsigned device archive (compile/link/asset-catalog verification)
        # ------------------------------------------------------------------
        ARCHIVE_PATH="${BUILD_DIR}/SWProgrammer.xcarchive"
        rm -rf "$ARCHIVE_PATH"
        UNSIGNED_SETTINGS=(
            "CODE_SIGNING_ALLOWED=NO"
            "CODE_SIGNING_REQUIRED=NO"
            "CODE_SIGN_IDENTITY="
            "DEVELOPMENT_TEAM="
        )
        swp_log "building Release for generic iOS device (unsigned)"
        "$XCODEBUILD" build \
            -project "$PROJECT" \
            -scheme "$SCHEME" \
            -configuration Release \
            -destination "generic/platform=iOS" \
            -destination-timeout 1 \
            -derivedDataPath "$DERIVED_DATA" \
            ENABLE_ONLY_ACTIVE_RESOURCES=NO \
            "${UNSIGNED_SETTINGS[@]}" \
            "${XCODE_EXTRA_ARGS[@]+"${XCODE_EXTRA_ARGS[@]}"}"

        swp_log "archiving unsigned device build"
        "$XCODEBUILD" archive \
            -project "$PROJECT" \
            -scheme "$SCHEME" \
            -configuration Release \
            -destination "generic/platform=iOS" \
            -destination-timeout 1 \
            -derivedDataPath "$DERIVED_DATA" \
            -archivePath "$ARCHIVE_PATH" \
            ENABLE_ONLY_ACTIVE_RESOURCES=NO \
            "${UNSIGNED_SETTINGS[@]}" \
            "${XCODE_EXTRA_ARGS[@]+"${XCODE_EXTRA_ARGS[@]}"}"

        [[ -d "$ARCHIVE_PATH" ]] || swp_die "archive not created: ${ARCHIVE_PATH}"
        if [[ ! -d "$ARCHIVE_PATH/Products/Applications/swprogrammer.app" ]]; then
            swp_warn "archive does not contain Products/Applications/swprogrammer.app; inspect ${ARCHIVE_PATH}"
        fi
        ARCHIVE_ZIP="${DIST_DIR}/SWProgrammer-${VERSION}-iOS-unsigned.xcarchive.zip"
        rm -f "$ARCHIVE_ZIP"
        swp_log "zipping unsigned archive: ${ARCHIVE_ZIP}"
        ditto -c -k --keepParent "$ARCHIVE_PATH" "$ARCHIVE_ZIP"
        ARTIFACTS+=("$ARCHIVE_ZIP")
        swp_warn "unsigned archives cannot be installed on devices or exported as IPA;"
        swp_warn "configure Apple signing and use --mode ipa to produce a distributable IPA."
        ;;

    ipa)
        # ------------------------------------------------------------------
        # Signed archive + exportArchive -> IPA
        # ------------------------------------------------------------------
        ARCHIVE_PATH="${BUILD_DIR}/SWProgrammer.xcarchive"
        EXPORT_DIR="${BUILD_DIR}/export"
        rm -rf "$ARCHIVE_PATH" "$EXPORT_DIR"
        SIGN_SETTINGS=()
        if [[ -n "$TEAM_ID" ]]; then
            SIGN_SETTINGS+=("DEVELOPMENT_TEAM=${TEAM_ID}")
        fi
        PROVISIONING_FLAG=()
        if [[ "$ALLOW_PROVISIONING_UPDATES" == "1" ]]; then
            PROVISIONING_FLAG+=("-allowProvisioningUpdates")
        fi

        swp_log "building signed Release for generic iOS device (team: ${TEAM_ID:-from project/default})"
        "$XCODEBUILD" build \
            -project "$PROJECT" \
            -scheme "$SCHEME" \
            -configuration Release \
            -destination "generic/platform=iOS" \
            -destination-timeout 1 \
            -derivedDataPath "$DERIVED_DATA" \
            ENABLE_ONLY_ACTIVE_RESOURCES=NO \
            "${SIGN_SETTINGS[@]+"${SIGN_SETTINGS[@]}"}" \
            "${PROVISIONING_FLAG[@]+"${PROVISIONING_FLAG[@]}"}" \
            "${XCODE_EXTRA_ARGS[@]+"${XCODE_EXTRA_ARGS[@]}"}"

        swp_log "archiving signed build"
        "$XCODEBUILD" archive \
            -project "$PROJECT" \
            -scheme "$SCHEME" \
            -configuration Release \
            -destination "generic/platform=iOS" \
            -destination-timeout 1 \
            -derivedDataPath "$DERIVED_DATA" \
            -archivePath "$ARCHIVE_PATH" \
            ENABLE_ONLY_ACTIVE_RESOURCES=NO \
            "${SIGN_SETTINGS[@]+"${SIGN_SETTINGS[@]}"}" \
            "${PROVISIONING_FLAG[@]+"${PROVISIONING_FLAG[@]}"}" \
            "${XCODE_EXTRA_ARGS[@]+"${XCODE_EXTRA_ARGS[@]}"}"

        [[ -d "$ARCHIVE_PATH" ]] || swp_die "archive not created: ${ARCHIVE_PATH}"

        # Resolve the ExportOptions plist: user-supplied file or generated from
        # packaging/ios/ExportOptions.plist with placeholders replaced.
        if [[ -n "$EXPORT_OPTIONS" ]]; then
            RESOLVED_EXPORT_OPTIONS="$(swp_abspath "$EXPORT_OPTIONS")"
            swp_log "using user-supplied ExportOptions: ${RESOLVED_EXPORT_OPTIONS}"
        else
            case "$EXPORT_METHOD" in
                *[!A-Za-z0-9_-]*|"") swp_die "invalid --export-method '${EXPORT_METHOD}'" ;;
            esac
            case "$TEAM_ID" in
                *[!A-Za-z0-9]*|"") swp_die "invalid --team-id '${TEAM_ID}'" ;;
            esac
            RESOLVED_EXPORT_OPTIONS="${BUILD_DIR}/ExportOptions.plist"
            sed -e "s/__SWP_EXPORT_METHOD__/${EXPORT_METHOD}/g" \
                -e "s/__SWP_TEAM_ID__/${TEAM_ID}/g" \
                "${SWP_REPO_ROOT}/packaging/ios/ExportOptions.plist" > "$RESOLVED_EXPORT_OPTIONS"
            plutil -lint "$RESOLVED_EXPORT_OPTIONS" >/dev/null
            swp_log "generated ExportOptions: ${RESOLVED_EXPORT_OPTIONS} (method=${EXPORT_METHOD}, team=${TEAM_ID})"
        fi

        swp_log "exporting IPA"
        "$XCODEBUILD" -exportArchive \
            -archivePath "$ARCHIVE_PATH" \
            -exportPath "$EXPORT_DIR" \
            -exportOptionsPlist "$RESOLVED_EXPORT_OPTIONS" \
            "${PROVISIONING_FLAG[@]+"${PROVISIONING_FLAG[@]}"}"

        IPA_SRC="$(find "$EXPORT_DIR" -maxdepth 2 -type f -name '*.ipa' | head -n 1 || true)"
        [[ -n "$IPA_SRC" ]] || swp_die "no .ipa produced under ${EXPORT_DIR}; inspect the export log above"
        IPA_DST="${DIST_DIR}/SWProgrammer-${VERSION}-iOS.ipa"
        cp -f "$IPA_SRC" "$IPA_DST"
        ARTIFACTS+=("$IPA_DST")
        swp_log "IPA: ${IPA_DST}"
        swp_log "the IPA is signed for the provisioning profile used by method '${EXPORT_METHOD}';"
        swp_log "for App Store Connect use --export-method app-store-connect (or upload via Xcode/Transporter)."
        ;;
esac

(
    cd "$DIST_DIR"
    swp_write_checksums "SHA256SUMS" "${ARTIFACTS[@]}"
)
for artifact in "${ARTIFACTS[@]}"; do
    swp_log "artifact: ${artifact} ($(ls -lh "$artifact" | awk '{print $5}'))"
done
swp_log "checksums: ${DIST_DIR}/SHA256SUMS"

if [[ "$MODE" != "ipa" ]]; then
    swp_log "capability note: iOS builds have no serial, UF2 volume or OpenOCD access;"
    swp_log "the simulator and firmware inspection work, with firmware imported through the Files picker."
fi
