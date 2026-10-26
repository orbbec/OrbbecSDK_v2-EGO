#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

SYSROOT="${1:-${ORBBLE_LINUX_ARM64_SYSROOT:-}}"
BUILD_DIR="${2:-build/linux-arm64-cross-gcc}"
BUILD_TYPE="${3:-Release}"
CROSS_PREFIX="${4:-${ORBBLE_LINUX_ARM64_CROSS_PREFIX:-aarch64-linux-gnu}}"
VENDOR_ROOT="${ORBBLE_VENDOR_ROOT:-}"

usage() {
  cat <<'EOF'
Usage:
  ./scripts/build_linux_arm64_cross_gcc.sh <sysroot> [build-dir] [build-type] [cross-prefix]

Examples:
  ./scripts/build_linux_arm64_cross_gcc.sh /opt/sysroots/ubuntu22.04-arm64
  ./scripts/build_linux_arm64_cross_gcc.sh /opt/sysroots/ubuntu22.04-arm64 build/linux-arm64 Release aarch64-linux-gnu

Environment variables:
  ORBBLE_LINUX_ARM64_SYSROOT
  ORBBLE_LINUX_ARM64_CROSS_PREFIX
  ORBBLE_VENDOR_ROOT
EOF
}

if [[ -z "${SYSROOT}" ]]; then
  echo "Linux arm64 sysroot is required." >&2
  usage >&2
  exit 1
fi

HOST_ARCH="$(uname -m 2>/dev/null || true)"
if [[ "${HOST_ARCH}" != "x86_64" && "${HOST_ARCH}" != "amd64" ]]; then
  echo "This script is intended for x64 Linux hosts. Current host architecture: ${HOST_ARCH:-unknown}" >&2
  exit 1
fi

if [[ "${SYSROOT}" != /* ]]; then
  SYSROOT="${PROJECT_ROOT}/${SYSROOT}"
fi

if [[ "${BUILD_DIR}" != /* ]]; then
  BUILD_DIR="${PROJECT_ROOT}/${BUILD_DIR}"
fi

if [[ ! -d "${SYSROOT}" ]]; then
  echo "Linux arm64 sysroot directory not found: ${SYSROOT}" >&2
  exit 1
fi

CC_BIN="${CROSS_PREFIX}-gcc"
CXX_BIN="${CROSS_PREFIX}-g++"
AR_BIN="${CROSS_PREFIX}-ar"
RANLIB_BIN="${CROSS_PREFIX}-ranlib"
READELF_BIN="${CROSS_PREFIX}-readelf"
STRIP_BIN="${CROSS_PREFIX}-strip"

require_command() {
  local command_name="$1"
  if ! command -v "${command_name}" >/dev/null 2>&1; then
    echo "Required command was not found in PATH: ${command_name}" >&2
    exit 1
  fi
}

require_command "${CC_BIN}"
require_command "${CXX_BIN}"
require_command "${AR_BIN}"
require_command "${RANLIB_BIN}"
require_command "pkg-config"
require_command "readlink"

append_pkgconfig_dir() {
  local dir="$1"
  if [[ -d "${dir}" ]]; then
    if [[ -n "${PKG_CONFIG_LIBDIR_VALUE}" ]]; then
      PKG_CONFIG_LIBDIR_VALUE="${PKG_CONFIG_LIBDIR_VALUE}:${dir}"
    else
      PKG_CONFIG_LIBDIR_VALUE="${dir}"
    fi
  fi
}

PKG_CONFIG_LIBDIR_VALUE=""
append_pkgconfig_dir "${SYSROOT}/usr/lib/aarch64-linux-gnu/pkgconfig"
append_pkgconfig_dir "${SYSROOT}/usr/lib64/pkgconfig"
append_pkgconfig_dir "${SYSROOT}/usr/lib/pkgconfig"
append_pkgconfig_dir "${SYSROOT}/lib/aarch64-linux-gnu/pkgconfig"
append_pkgconfig_dir "${SYSROOT}/lib64/pkgconfig"
append_pkgconfig_dir "${SYSROOT}/lib/pkgconfig"
append_pkgconfig_dir "${SYSROOT}/usr/share/pkgconfig"

if [[ -z "${PKG_CONFIG_LIBDIR_VALUE}" ]]; then
  echo "No pkg-config directories were found in sysroot: ${SYSROOT}" >&2
  echo "Expected something like usr/lib/aarch64-linux-gnu/pkgconfig." >&2
  exit 1
fi

resolve_sysroot_library() {
  local candidate="$1"
  local target=""

  if [[ -f "${candidate}" ]]; then
    printf '%s\n' "${candidate}"
    return 0
  fi

  if [[ -L "${candidate}" ]]; then
    target="$(readlink "${candidate}")"
    if [[ "${target}" == /* ]]; then
      target="${SYSROOT}${target}"
    else
      target="$(dirname "${candidate}")/${target}"
    fi

    if [[ -f "${target}" ]]; then
      printf '%s\n' "${target}"
      return 0
    fi
  fi

  return 1
}

DBUS1_SHARED_LIB=""
for candidate in \
  "${SYSROOT}/usr/lib/aarch64-linux-gnu/libdbus-1.so" \
  "${SYSROOT}/lib/aarch64-linux-gnu/libdbus-1.so" \
  "${SYSROOT}/usr/lib64/libdbus-1.so" \
  "${SYSROOT}/usr/lib/libdbus-1.so"; do
  if resolved_library="$(resolve_sysroot_library "${candidate}")"; then
    DBUS1_SHARED_LIB="${resolved_library}"
    break
  fi
done

if [[ -z "${DBUS1_SHARED_LIB}" ]]; then
  echo "libdbus-1.so was not found in the arm64 sysroot." >&2
  echo "Install the arm64 libdbus-1-dev package into the sysroot and retry." >&2
  exit 1
fi

if [[ ! -d "${SYSROOT}/usr/include/dbus-1.0" ]]; then
  echo "DBus headers were not found in the arm64 sysroot: ${SYSROOT}/usr/include/dbus-1.0" >&2
  echo "Install the arm64 libdbus-1-dev package into the sysroot and retry." >&2
  exit 1
fi

mkdir -p "${BUILD_DIR}/cmake"
TOOLCHAIN_FILE="${BUILD_DIR}/cmake/linux-aarch64-cross-gcc-toolchain.cmake"

STRIP_LINE=""
if command -v "${STRIP_BIN}" >/dev/null 2>&1; then
  STRIP_LINE="set(CMAKE_STRIP \"${STRIP_BIN}\")"
fi

cat > "${TOOLCHAIN_FILE}" <<EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_LIBRARY_ARCHITECTURE aarch64-linux-gnu)

set(CMAKE_C_COMPILER "${CC_BIN}")
set(CMAKE_CXX_COMPILER "${CXX_BIN}")
set(CMAKE_AR "${AR_BIN}")
set(CMAKE_RANLIB "${RANLIB_BIN}")
${STRIP_LINE}

set(CMAKE_SYSROOT "${SYSROOT}")
set(CMAKE_FIND_ROOT_PATH "${SYSROOT}")
set(CMAKE_FIND_LIBRARY_SUFFIXES ".so" ".a")

# Static try-compiles do not perform a real pthread link check.  Without these
# overrides, FindThreads can mistake an Ubuntu 18.04 sysroot for a libc that
# provides pthread and omit -pthread from the final link command.
set(THREADS_PREFER_PTHREAD_FLAG TRUE CACHE BOOL "Prefer the GCC -pthread flag" FORCE)
set(CMAKE_HAVE_LIBC_PTHREAD FALSE CACHE INTERNAL "Require an explicit pthread link flag" FORCE)

set(DBus1_NO_CONFIG ON CACHE BOOL "Skip DBus1Config in cross sysroots" FORCE)
set(DBus1_INCLUDE_DIR "${SYSROOT}/usr/include/dbus-1.0" CACHE PATH "DBus1 include directory" FORCE)
set(DBus1_ARCH_INCLUDE_DIR "${SYSROOT}/usr/lib/aarch64-linux-gnu/dbus-1.0/include" CACHE PATH "DBus1 arch include directory" FORCE)
set(DBus1_LIBRARY "${DBUS1_SHARED_LIB}" CACHE FILEPATH "DBus1 shared library" FORCE)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(ENV{PKG_CONFIG_SYSROOT_DIR} "${SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR} "${PKG_CONFIG_LIBDIR_VALUE}")
set(ENV{PKG_CONFIG_PATH} "")
EOF

export PKG_CONFIG_SYSROOT_DIR="${SYSROOT}"
export PKG_CONFIG_LIBDIR="${PKG_CONFIG_LIBDIR_VALUE}"
export PKG_CONFIG_PATH=""

if [[ -n "${VENDOR_ROOT}" ]]; then
  export ORBBLE_VENDOR_ROOT="${VENDOR_ROOT}"
fi

"${SCRIPT_DIR}/build_linux_arm64.sh" "${BUILD_DIR}" "${BUILD_TYPE}" "${TOOLCHAIN_FILE}"

LIB_PATH="${BUILD_DIR}/lib/libOrbBle.so"
if [[ ! -f "${LIB_PATH}" ]]; then
  echo "Expected Linux arm64 shared library was not created: ${LIB_PATH}" >&2
  exit 1
fi

if command -v "${READELF_BIN}" >/dev/null 2>&1; then
  if ! "${READELF_BIN}" -h "${LIB_PATH}" | grep -Eq 'Machine:[[:space:]]*(AArch64|ARM aarch64)'; then
    echo "Cross-compiled library is not an AArch64 ELF: ${LIB_PATH}" >&2
    "${READELF_BIN}" -h "${LIB_PATH}" >&2
    exit 1
  fi
fi

echo "Linux arm64 cross build completed: ${BUILD_DIR} (${BUILD_TYPE}, ${CROSS_PREFIX})"
