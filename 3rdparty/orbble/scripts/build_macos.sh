#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

BUILD_TYPE="${1:-Release}"
MACOS_DEPLOYMENT_TARGET="${2:-12.0}"
MACOS_ARCHS="${3:-$(uname -m)}"
BUILD_DIR="${4:-build/macos}"
MACOS_CODESIGN_IDENTITY="${5:-${ORBBLE_MACOS_CODESIGN_IDENTITY:--}}"
VENDOR_ROOT="${ORBBLE_VENDOR_ROOT:-${PROJECT_ROOT}/src/vendor/orbble}"

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "macOS builds must be run on macOS." >&2
  exit 1
fi

if ! command -v cmake >/dev/null 2>&1; then
  echo "cmake was not found in PATH." >&2
  exit 1
fi

if ! xcrun --find clang >/dev/null 2>&1; then
  echo "Xcode command-line tools were not found. Install Xcode or run xcode-select --install first." >&2
  exit 1
fi

if [[ ! -f "${VENDOR_ROOT}/orbble/CMakeLists.txt" ]]; then
  echo "Vendor source tree was not found: ${VENDOR_ROOT}" >&2
  exit 1
fi

if [[ "${BUILD_DIR}" != /* ]]; then
  BUILD_DIR="${PROJECT_ROOT}/${BUILD_DIR}"
fi

cmake -S "${PROJECT_ROOT}" -B "${BUILD_DIR}" \
  -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
  -DCMAKE_OSX_SYSROOT=macosx \
  -DCMAKE_OSX_ARCHITECTURES="${MACOS_ARCHS}" \
  -DCMAKE_OSX_DEPLOYMENT_TARGET="${MACOS_DEPLOYMENT_TARGET}" \
  -DORBBLE_MACOS_CODESIGN_IDENTITY="${MACOS_CODESIGN_IDENTITY}" \
  -DORBBLE_BACKEND=vendor \
  -DORBBLE_BUILD_DEMO=ON \
  -DORBBLE_VENDOR_ROOT="${VENDOR_ROOT}"

cmake --build "${BUILD_DIR}" --config "${BUILD_TYPE}"

echo "macOS build completed: ${BUILD_DIR} (${MACOS_ARCHS}, ${BUILD_TYPE})"
echo "Library: ${BUILD_DIR}/lib/libOrbBle.dylib"
echo "Demos: ${BUILD_DIR}/bin/OrbBleDemo, ${BUILD_DIR}/bin/OrbBleScanDemo, ${BUILD_DIR}/bin/MultiDeviceWifiConfigDemo"
