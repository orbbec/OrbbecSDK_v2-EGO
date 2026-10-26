#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/release_version.sh"

VERSION="$(resolve_release_version "${1:-}")"
DEVICE_BUILD_DIR="${2:-build/ios-iphoneos}"
SIMULATOR_BUILD_DIR="${3:-build/ios-iphonesimulator}"
BUILD_TYPE="${4:-Release}"
RELEASE_ROOT="${5:-release}"

bash "${SCRIPT_DIR}/package_release_ios.sh" "${VERSION}" "${DEVICE_BUILD_DIR}" "${SIMULATOR_BUILD_DIR}" "${BUILD_TYPE}" "${RELEASE_ROOT}"
bash "${SCRIPT_DIR}/zip_release_ios.sh" "${VERSION}" "${RELEASE_ROOT}"
