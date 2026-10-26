#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

BUILD_TYPE="${1:-Release}"
IOS_DEPLOYMENT_TARGET="${2:-13.0}"
DEVICE_ARCHS="${3:-arm64}"
SIMULATOR_ARCHS="${4:-arm64;x86_64}"
BUILD_DIR_PREFIX="${5:-build/ios}"
VENDOR_ROOT="${ORBBLE_VENDOR_ROOT:-${PROJECT_ROOT}/src/vendor/orbble}"

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "iOS builds must be run on macOS." >&2
  exit 1
fi

if ! command -v cmake >/dev/null 2>&1; then
  echo "cmake was not found in PATH." >&2
  exit 1
fi

if ! xcodebuild -version >/dev/null 2>&1; then
  echo "Xcode command-line tools were not found. Run xcode-select --install first." >&2
  exit 1
fi

if [[ ! -f "${VENDOR_ROOT}/orbble/CMakeLists.txt" ]]; then
  echo "Vendor source tree was not found: ${VENDOR_ROOT}" >&2
  exit 1
fi

configure_and_build() {
  local sdk_name="$1"
  local sysroot="$2"
  local archs="$3"
  local build_dir="${PROJECT_ROOT}/${BUILD_DIR_PREFIX}-${sdk_name}"

  cmake -S "${PROJECT_ROOT}" -B "${build_dir}" -G Xcode \
    -DCMAKE_SYSTEM_NAME=iOS \
    -DCMAKE_OSX_SYSROOT="${sysroot}" \
    -DCMAKE_OSX_ARCHITECTURES="${archs}" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="${IOS_DEPLOYMENT_TARGET}" \
    -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
    -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO \
    -DCMAKE_XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH=NO \
    -DORBBLE_BACKEND=vendor \
    -DORBBLE_BUILD_CHECKS=OFF \
    -DORBBLE_BUILD_DEMO=OFF \
    -DORBBLE_VENDOR_ROOT="${VENDOR_ROOT}"

  cmake --build "${build_dir}" --config "${BUILD_TYPE}"

  echo "iOS build completed: ${build_dir} (${sdk_name}, ${archs}, ${BUILD_TYPE})"
}

configure_and_build "iphoneos" "iphoneos" "${DEVICE_ARCHS}"
configure_and_build "iphonesimulator" "iphonesimulator" "${SIMULATOR_ARCHS}"
