#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

BUILD_DIR="${1:-build/linux-arm64}"
BUILD_TYPE="${2:-Release}"
TOOLCHAIN_FILE="${3:-${ORBBLE_LINUX_ARM64_TOOLCHAIN_FILE:-}}"
VENDOR_ROOT="${ORBBLE_VENDOR_ROOT:-}"

if [[ "${BUILD_DIR}" != /* ]]; then
  BUILD_DIR="${PROJECT_ROOT}/${BUILD_DIR}"
fi

if [[ -n "${TOOLCHAIN_FILE}" && "${TOOLCHAIN_FILE}" != /* ]]; then
  TOOLCHAIN_FILE="${PROJECT_ROOT}/${TOOLCHAIN_FILE}"
fi

if [[ -n "${TOOLCHAIN_FILE}" && ! -f "${TOOLCHAIN_FILE}" ]]; then
  echo "Linux arm64 CMake toolchain file not found: ${TOOLCHAIN_FILE}" >&2
  exit 1
fi

HOST_ARCH="$(uname -m 2>/dev/null || true)"
if [[ -z "${TOOLCHAIN_FILE}" && "${HOST_ARCH}" != "aarch64" && "${HOST_ARCH}" != "arm64" ]]; then
  echo "Linux arm64 build must run on an arm64 host or pass a CMake toolchain file." >&2
  echo "Host architecture: ${HOST_ARCH:-unknown}" >&2
  echo "Usage: $0 [build-dir] [build-type] [toolchain-file]" >&2
  echo "Or set ORBBLE_LINUX_ARM64_TOOLCHAIN_FILE=/path/to/toolchain.cmake" >&2
  exit 1
fi

cmake_args=(
  -DCMAKE_BUILD_TYPE="${BUILD_TYPE}"
  -DORBBLE_BACKEND=vendor
)

if [[ -n "${TOOLCHAIN_FILE}" ]]; then
  cmake_args+=(
    -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN_FILE}"
    -DCMAKE_SYSTEM_PROCESSOR=aarch64
  )
fi

if [[ -n "${VENDOR_ROOT}" ]]; then
  cmake_args+=(
    -DORBBLE_VENDOR_ROOT="${VENDOR_ROOT}"
  )
fi

cmake -S "${PROJECT_ROOT}" -B "${BUILD_DIR}" "${cmake_args[@]}"
cmake --build "${BUILD_DIR}" --config "${BUILD_TYPE}"

LIB_PATH="${BUILD_DIR}/lib/libOrbBle.so"
if [[ ! -f "${LIB_PATH}" ]]; then
  echo "Expected Linux arm64 shared library was not created: ${LIB_PATH}" >&2
  exit 1
fi

if command -v readelf >/dev/null 2>&1; then
  if ! readelf -h "${LIB_PATH}" | grep -Eq 'Machine:[[:space:]]*(AArch64|ARM aarch64)'; then
    echo "Built library is not an AArch64 ELF: ${LIB_PATH}" >&2
    readelf -h "${LIB_PATH}" >&2
    exit 1
  fi
elif command -v file >/dev/null 2>&1; then
  if ! file "${LIB_PATH}" | grep -Eiq 'aarch64|arm64'; then
    echo "Built library is not reported as arm64/AArch64: ${LIB_PATH}" >&2
    file "${LIB_PATH}" >&2
    exit 1
  fi
else
  echo "Warning: readelf/file not found; skipping arm64 ELF verification." >&2
fi

echo "Linux arm64 build completed: ${BUILD_DIR} (${BUILD_TYPE})"
