#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

BUILD_DIR="${1:-build/linux}"
BUILD_TYPE="${2:-Release}"
VENDOR_ROOT="${ORBBLE_VENDOR_ROOT:-${PROJECT_ROOT}/src/vendor/orbble}"

if [[ ! -f "${VENDOR_ROOT}/orbble/CMakeLists.txt" ]]; then
  echo "Vendor source tree was not found: ${VENDOR_ROOT}" >&2
  exit 1
fi

if [[ "${BUILD_DIR}" != /* ]]; then
  BUILD_DIR="${PROJECT_ROOT}/${BUILD_DIR}"
fi

cmake -S "${PROJECT_ROOT}" -B "${BUILD_DIR}" \
  -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
  -DORBBLE_BACKEND=vendor \
  -DORBBLE_VENDOR_ROOT="${VENDOR_ROOT}" \
  -DORBBLE_BUILD_DEMO=ON
cmake --build "${BUILD_DIR}" --config "${BUILD_TYPE}"

echo "Linux build completed: ${BUILD_DIR} (${BUILD_TYPE})"
