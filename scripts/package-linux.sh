#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
#
# package-linux.sh - build and package SWProgrammer for Linux/BSD desktop Unix.
#
# Produces CPack packages (TGZ by default; DEB/RPM when the packaging tools are
# installed) plus optional AppImage output and SHA256SUMS. Run it on the target
# distribution/architecture (or in a matching container) so that dpkg-shlibdeps
# and RPM dependency discovery see the right system libraries.
#
# The installed executable links against the system Qt 6 libraries; DEB/RPM
# packages declare the shared-library dependencies and document the QML runtime
# module packages in packaging/linux/README.md. Use an AppImage (or build Qt
# statically) when a self-contained bundle is required.

set -euo pipefail

. "$(dirname "$0")/lib/common.sh"
SWP_LOG_TAG="package-linux"

usage() {
    cat <<'EOF'
Usage: scripts/package-linux.sh [options]

Build and package SWProgrammer on Linux (or another desktop Unix).

Options:
  --build-dir DIR        Build directory (default: build/linux-package)
  --dist-dir DIR         Artifact directory (default: dist/linux)
  --qt-prefix DIR        Qt prefix (default: $QT_ROOT, $QT_ROOT_DIR, $QTDIR, or
                         CMake's Qt search)
  --generators LIST      Semicolon-separated CPack generators, e.g. "TGZ;DEB".
                         Default: TGZ + DEB (if dpkg-deb) + RPM (if rpmbuild)
  --deb-depends LIST     Extra Debian Depends entries, comma/semicolon separated
                         (e.g. "qml6-module-qtquick,qml6-module-qtquick-controls")
  --deb-recommends LIST  Optional Debian Recommends entries
  --rpm-requires LIST    Extra RPM Requires entries
  --appimage             Best-effort AppImage via linuxdeploy + Qt plugin
  --skip-build           Reuse an existing build directory
  --clean                Remove the build directory before configuring
  --extra-cmake-args ARG Extra arguments for CMake (single quoted string)
  -h, --help             Show this help

Environment:
  QT_ROOT / QT_ROOT_DIR / QTDIR   Qt installation prefix
  SWP_EXTRA_CMAKE_ARGS            Extra CMake arguments (word-split)
  JOBS                            Parallel build jobs

Artifacts (dist-dir):
  SWProgrammer-<version>-Linux-<arch>.tar.gz
  swprogrammer_<version>_<debarch>.deb        (when dpkg-deb is available)
  swprogrammer-<version>-1.<arch>.rpm         (when rpmbuild is available)
  SWProgrammer-<version>-<arch>.AppImage      (with --appimage)
  SHA256SUMS

Examples:
  scripts/package-linux.sh
  scripts/package-linux.sh --generators "TGZ;DEB" --deb-depends "qml6-module-qtquick,qml6-module-qtquick-controls"
  scripts/package-linux.sh --appimage
EOF
}

BUILD_DIR="${SWP_REPO_ROOT}/build/linux-package"
DIST_DIR="${SWP_REPO_ROOT}/dist/linux"
QT_PREFIX=""
GENERATORS=""
DEB_DEPENDS=""
DEB_RECOMMENDS=""
RPM_REQUIRES=""
DO_APPIMAGE=0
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
        --generators) GENERATORS="${2:?--generators needs a value}"; shift 2 ;;
        --generators=*) GENERATORS="${1#*=}"; shift ;;
        --deb-depends) DEB_DEPENDS="${2:?--deb-depends needs a value}"; shift 2 ;;
        --deb-depends=*) DEB_DEPENDS="${1#*=}"; shift ;;
        --deb-recommends) DEB_RECOMMENDS="${2:?--deb-recommends needs a value}"; shift 2 ;;
        --deb-recommends=*) DEB_RECOMMENDS="${1#*=}"; shift ;;
        --rpm-requires) RPM_REQUIRES="${2:?--rpm-requires needs a value}"; shift 2 ;;
        --rpm-requires=*) RPM_REQUIRES="${1#*=}"; shift ;;
        --appimage) DO_APPIMAGE=1; shift ;;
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
swp_require cpack "part of CMake"

HOST_OS="$(uname -s)"
if [[ "$HOST_OS" != "Linux" ]]; then
    swp_warn "package-linux.sh is running on ${HOST_OS}; DEB/RPM generation requires Linux packaging tools and is likely to be skipped."
fi

if [[ -z "$QT_PREFIX" ]]; then
    if QT_PREFIX="$(swp_qt_prefix)"; then
        swp_log "using Qt prefix from environment: ${QT_PREFIX}"
    else
        QT_PREFIX=""
    fi
fi
if [[ -n "$QT_PREFIX" && ! -d "$QT_PREFIX" ]]; then
    swp_die "Qt prefix does not exist: ${QT_PREFIX}"
fi

# Decide generators when not explicitly requested.
if [[ -z "$GENERATORS" ]]; then
    GENERATORS="TGZ"
    if [[ "$HOST_OS" == "Linux" ]]; then
        if swp_have dpkg-deb; then
            GENERATORS="${GENERATORS};DEB"
        fi
        if swp_have rpmbuild; then
            GENERATORS="${GENERATORS};RPM"
        fi
    fi
fi

# Drop generators whose tools are missing, with a clear warning.
EFFECTIVE_GENERATORS=""
IFS=';' read -r -a REQUESTED_GENERATORS <<< "$GENERATORS"
for gen in "${REQUESTED_GENERATORS[@]}"; do
    case "$gen" in
        ""|" ") continue ;;
        TGZ|ZIP|TBZ2|TXZ|TZ) EFFECTIVE_GENERATORS="${EFFECTIVE_GENERATORS:+${EFFECTIVE_GENERATORS};}${gen}" ;;
        DEB)
            if swp_have dpkg-deb; then
                EFFECTIVE_GENERATORS="${EFFECTIVE_GENERATORS:+${EFFECTIVE_GENERATORS};}${gen}"
            else
                swp_warn "skipping DEB: dpkg-deb not found (install dpkg-dev on Debian/Ubuntu)"
            fi
            ;;
        RPM)
            if swp_have rpmbuild; then
                EFFECTIVE_GENERATORS="${EFFECTIVE_GENERATORS:+${EFFECTIVE_GENERATORS};}${gen}"
            else
                swp_warn "skipping RPM: rpmbuild not found (install rpm-build on Fedora/RHEL, rpm on Debian/Ubuntu)"
            fi
            ;;
        *)
            swp_warn "ignoring unsupported generator '${gen}' (supported: TGZ, ZIP, TBZ2, TXZ, DEB, RPM)"
            ;;
    esac
done
if [[ -z "$EFFECTIVE_GENERATORS" ]]; then
    swp_die "no usable CPack generators (requested: ${GENERATORS}); install the packaging tools or pass --generators TGZ"
fi
swp_log "CPack generators: ${EFFECTIVE_GENERATORS}"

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
        "-DCMAKE_BUILD_TYPE=Release"
        "-DSWP_BUILD_TESTS=OFF"
        "-DSWP_CPACK_GENERATORS=${EFFECTIVE_GENERATORS}"
    )
    if [[ -n "$QT_PREFIX" ]]; then
        CONFIGURE_ARGS+=("-DCMAKE_PREFIX_PATH=${QT_PREFIX}")
    fi
    if [[ -n "$DEB_DEPENDS" ]]; then
        CONFIGURE_ARGS+=("-DSWP_DEB_DEPENDS=${DEB_DEPENDS}")
    fi
    if [[ -n "$DEB_RECOMMENDS" ]]; then
        CONFIGURE_ARGS+=("-DSWP_DEB_RECOMMENDS=${DEB_RECOMMENDS}")
    fi
    if [[ -n "$RPM_REQUIRES" ]]; then
        CONFIGURE_ARGS+=("-DSWP_RPM_REQUIRES=${RPM_REQUIRES}")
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
    swp_log "configuring ${BUILD_DIR}"
    swp_configure "$CMAKE_BIN" "$BUILD_DIR" "${CONFIGURE_ARGS[@]}"
    swp_log "building swprogrammer (Release)"
    swp_build "$BUILD_DIR" swprogrammer
else
    swp_log "reusing existing build in ${BUILD_DIR}"
fi

# ---------------------------------------------------------------------------
# Desktop integration validation (best-effort; installed files are validated)
# ---------------------------------------------------------------------------
STAGE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/swp-linux-stage.XXXXXX")"
trap 'rm -rf "$STAGE_DIR"' EXIT
"$CMAKE_BIN" --install "$BUILD_DIR" --prefix "$STAGE_DIR" --config Release >/dev/null
swp_log "staged install tree for validation: ${STAGE_DIR}"
if [[ -x "${STAGE_DIR}/bin/swprogrammer" ]]; then
    swp_log "installed binary present: bin/swprogrammer"
else
    swp_warn "staged install tree has no bin/swprogrammer; expected for a desktop build"
fi

DESKTOP_INSTALLED="${STAGE_DIR}/share/applications/io.swprogrammer.SWProgrammer.desktop"
METAINFO_INSTALLED="${STAGE_DIR}/share/metainfo/io.swprogrammer.SWProgrammer.metainfo.xml"
if [[ -f "$DESKTOP_INSTALLED" ]]; then
    if swp_have desktop-file-validate; then
        if desktop-file-validate "$DESKTOP_INSTALLED"; then
            swp_log "desktop-file-validate: OK"
        else
            swp_warn "desktop-file-validate reported issues for ${DESKTOP_INSTALLED}"
        fi
    else
        swp_log "desktop-file-validate not installed; skipping desktop entry validation"
    fi
else
    swp_warn "desktop entry not installed at ${DESKTOP_INSTALLED}"
fi
if [[ -f "$METAINFO_INSTALLED" ]]; then
    if swp_have appstreamcli; then
        if appstreamcli validate --no-net "$METAINFO_INSTALLED" 2>&1 | sed 's/^/    /'; then
            swp_log "appstreamcli validate: OK"
        else
            swp_warn "appstreamcli reported issues for ${METAINFO_INSTALLED} (see output above)"
        fi
    else
        swp_log "appstreamcli not installed; skipping AppStream validation"
    fi
else
    swp_warn "AppStream metainfo not installed at ${METAINFO_INSTALLED}"
fi

# ---------------------------------------------------------------------------
# CPack packages
# ---------------------------------------------------------------------------
CPACK_ARGS=("--config" "${BUILD_DIR}/CPackConfig.cmake")
if ! swp_have dpkg-shlibdeps; then
    CPACK_ARGS+=("-D" "CPACK_DEBIAN_PACKAGE_SHLIBDEPS=OFF")
fi

IFS=';' read -r -a GEN_LIST <<< "$EFFECTIVE_GENERATORS"
for gen in "${GEN_LIST[@]}"; do
    gen="$(printf '%s' "$gen" | tr -d '[:space:]')"
    [[ -n "$gen" ]] || continue
    swp_log "running CPack generator ${gen}"
    (
        cd "$DIST_DIR"
        cpack "${CPACK_ARGS[@]}" -G "$gen" -B "$DIST_DIR"
    )
done
rm -rf "${DIST_DIR}/_CPack_Packages"

# ---------------------------------------------------------------------------
# Optional AppImage (best-effort; requires linuxdeploy + linuxdeploy-plugin-qt)
# ---------------------------------------------------------------------------
if [[ "$DO_APPIMAGE" -eq 1 ]]; then
    if swp_have linuxdeploy; then
        APP_DIR="${BUILD_DIR}/AppDir"
        rm -rf "$APP_DIR"
        mkdir -p "$APP_DIR"
        "$CMAKE_BIN" --install "$BUILD_DIR" --prefix "${APP_DIR}/usr" --config Release >/dev/null
        LINUXDEPLOY_QT_PLUGIN="$(command -v linuxdeploy-plugin-qt || true)"
        if [[ -z "$LINUXDEPLOY_QT_PLUGIN" ]]; then
            swp_warn "linuxdeploy-plugin-qt not found; install it on PATH to build an AppImage"
        else
            if [[ -z "${QMAKE:-}" ]]; then
                if [[ -n "$QT_PREFIX" && -x "${QT_PREFIX}/bin/qmake6" ]]; then
                    export QMAKE="${QT_PREFIX}/bin/qmake6"
                elif [[ -n "$QT_PREFIX" && -x "${QT_PREFIX}/bin/qmake" ]]; then
                    export QMAKE="${QT_PREFIX}/bin/qmake"
                fi
            fi
            swp_log "building AppImage with linuxdeploy (QMAKE=${QMAKE:-auto})"
            (
                cd "$DIST_DIR"
                linuxdeploy \
                    --appdir "$APP_DIR" \
                    --executable "${APP_DIR}/usr/bin/swprogrammer" \
                    --desktop-file "${APP_DIR}/usr/share/applications/io.swprogrammer.SWProgrammer.desktop" \
                    --icon-file "${APP_DIR}/usr/share/icons/hicolor/512x512/apps/io.swprogrammer.SWProgrammer.png" \
                    --plugin qt \
                    --output appimage
            ) || swp_warn "linuxdeploy failed; AppImage was not produced (other artifacts remain valid)"
        fi
    else
        swp_warn "linuxdeploy not found; skipping AppImage (install linuxdeploy and linuxdeploy-plugin-qt)"
    fi
fi

# ---------------------------------------------------------------------------
# Checksums and summary
# ---------------------------------------------------------------------------
ARTIFACTS=()
while IFS= read -r -d '' file; do
    ARTIFACTS+=("$file")
done < <(find "$DIST_DIR" -maxdepth 1 -type f \
    \( -name '*.tar.gz' -o -name '*.tar.bz2' -o -name '*.tar.xz' -o -name '*.zip' \
       -o -name '*.deb' -o -name '*.rpm' -o -name '*.AppImage' \) -print0 | sort)

if [[ ${#ARTIFACTS[@]} -eq 0 ]]; then
    swp_die "no packages were produced in ${DIST_DIR}"
fi

(
    cd "$DIST_DIR"
    swp_write_checksums "SHA256SUMS" "${ARTIFACTS[@]}"
)
swp_log "artifacts:"
for artifact in "${ARTIFACTS[@]}"; do
    swp_log "  ${artifact} ($(ls -lh "$artifact" | awk '{print $5}'))"
done
swp_log "checksums: ${DIST_DIR}/SHA256SUMS"
swp_log "DEB/RPM note: QML runtime modules are separate distro packages; see packaging/linux/README.md"
swp_log "for the recommended dependency list (or pass --deb-depends/--rpm-requires)."
