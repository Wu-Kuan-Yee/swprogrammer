#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
#
# Shared helpers for SWProgrammer build and packaging scripts.
# Source this file from scripts in scripts/ (do not execute directly):
#
#   . "$(dirname "$0")/lib/common.sh"
#
# Requires bash (>= 3.2; macOS system bash is sufficient). All functions are
# prefixed with swp_ to avoid clashing with caller variables.

if [[ -n "${SWP_COMMON_SH_LOADED:-}" ]]; then
    return 0
fi
SWP_COMMON_SH_LOADED=1

_swp_this_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SWP_REPO_ROOT="$(cd "${_swp_this_dir}/../.." && pwd)"
SWP_SCRIPTS_DIR="${SWP_REPO_ROOT}/scripts"
unset _swp_this_dir

# ---------------------------------------------------------------------------
# Logging
# ---------------------------------------------------------------------------
swp_log() {
    printf '[%s] %s\n' "${SWP_LOG_TAG:-swp}" "$*"
}

swp_warn() {
    printf '[%s] warning: %s\n' "${SWP_LOG_TAG:-swp}" "$*" >&2
}

swp_die() {
    printf '[%s] error: %s\n' "${SWP_LOG_TAG:-swp}" "$*" >&2
    exit 1
}

swp_have() {
    command -v "$1" >/dev/null 2>&1
}

# Lowercase a string without relying on bash 4's ${var,,} expansion (macOS
# ships bash 3.2 as /bin/bash).
swp_lower() {
    printf '%s' "$1" | tr '[:upper:]' '[:lower:]'
}

swp_require() {
    local cmd="$1"
    local hint="${2:-}"
    if ! command -v "$cmd" >/dev/null 2>&1; then
        if [[ -n "$hint" ]]; then
            swp_die "required command '${cmd}' not found (${hint})"
        else
            swp_die "required command '${cmd}' not found"
        fi
    fi
}

# ---------------------------------------------------------------------------
# Repository / environment helpers
# ---------------------------------------------------------------------------
# Print the project version from the top-level CMakeLists.txt ("VERSION x.y.z").
swp_project_version() {
    sed -n 's/^[[:space:]]*VERSION[[:space:]]\{1,\}\([0-9][0-9.]*\).*/\1/p' \
        "${SWP_REPO_ROOT}/CMakeLists.txt" | head -n 1
}

# Print the first defined Qt prefix from --qt-prefix style arguments or the
# conventional environment variables. Returns non-zero if none is set.
swp_qt_prefix() {
    local candidate
    for candidate in "${SWP_QT_PREFIX:-}" "${QT_ROOT:-}" "${QT_ROOT_DIR:-}" "${QTDIR:-}"; do
        if [[ -n "$candidate" ]]; then
            printf '%s\n' "$candidate"
            return 0
        fi
    done
    return 1
}

# Resolve a path to an absolute path without requiring it to exist.
swp_abspath() {
    local p="$1"
    case "$p" in
        /*) printf '%s\n' "$p" ;;
        *) printf '%s/%s\n' "$(pwd)" "$p" ;;
    esac
}

# Canonical host architecture name used in artifact filenames.
swp_arch_name() {
    local m
    m="$(uname -m 2>/dev/null || echo unknown)"
    case "$m" in
        x86_64|amd64) printf 'x86_64\n' ;;
        arm64|aarch64) printf 'arm64\n' ;;
        armv7l|armv7) printf 'armv7\n' ;;
        i386|i686) printf 'x86\n' ;;
        riscv64) printf 'riscv64\n' ;;
        *) printf '%s\n' "$m" ;;
    esac
}

# Print a SHA-256 digest for a file using whichever tool is available.
swp_sha256() {
    local file="$1"
    if swp_have shasum; then
        shasum -a 256 "$file" | awk '{print $1}'
    elif swp_have sha256sum; then
        sha256sum "$file" | awk '{print $1}'
    elif swp_have openssl; then
        openssl dgst -sha256 "$file" | awk '{print $NF}'
    elif swp_have python3; then
        python3 - "$file" <<'PY'
import hashlib, sys
h = hashlib.sha256()
with open(sys.argv[1], "rb") as fh:
    for chunk in iter(lambda: fh.read(1024 * 1024), b""):
        h.update(chunk)
print(h.hexdigest())
PY
    else
        return 1
    fi
}

# Write a SHA256SUMS file for the files passed as arguments. The checksum file
# is written in the current directory (callers cd to the artifact directory).
swp_write_checksums() {
    local out="$1"
    shift
    local file
    : > "$out"
    for file in "$@"; do
        if [[ -f "$file" ]]; then
            printf '%s  %s\n' "$(swp_sha256 "$file")" "$(basename "$file")" >> "$out"
        fi
    done
}

# Number of parallel jobs for cmake --build.
swp_jobs() {
    if [[ -n "${JOBS:-}" ]]; then
        printf '%s\n' "$JOBS"
    elif swp_have nproc; then
        nproc
    elif swp_have sysctl; then
        sysctl -n hw.ncpu 2>/dev/null || printf '4\n'
    else
        printf '4\n'
    fi
}

# Configure a CMake project with the given tool (cmake or qt-cmake). Uses Ninja
# when available (Qt's preferred generator and what CI installs), otherwise
# falls back to the default generator selected by CMake.
#
# Usage: swp_configure <cmake-or-qt-cmake> <build-dir> [cmake arguments...]
swp_configure() {
    local tool="$1"
    local build_dir="$2"
    shift 2
    if swp_have ninja; then
        "$tool" -S "${SWP_REPO_ROOT}" -B "${build_dir}" -G Ninja "$@"
    else
        "$tool" -S "${SWP_REPO_ROOT}" -B "${build_dir}" "$@"
    fi
}

# Build a CMake target in parallel.
# Usage: swp_build <build-dir> <target> [extra cmake --build arguments...]
swp_build() {
    local build_dir="$1"
    local target="$2"
    shift 2
    cmake --build "${build_dir}" --target "${target}" --parallel "$(swp_jobs)" "$@"
}
