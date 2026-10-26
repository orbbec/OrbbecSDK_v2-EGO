#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/release_version.sh"

VERSION="$(resolve_release_version "${1:-}")"
LINUX_BUILD_DIR="${2:-build/linux-arm64}"
RELEASE_ROOT="${3:-release}"
BUILD_TYPE="${4:-Release}"
TOOLCHAIN_FILE="${5:-${ORBBLE_LINUX_ARM64_TOOLCHAIN_FILE:-}}"
LINUX_ARCH="arm64"

"${SCRIPT_DIR}/build_linux_arm64.sh" "${LINUX_BUILD_DIR}" "${BUILD_TYPE}" "${TOOLCHAIN_FILE}"
"${SCRIPT_DIR}/package_release_linux.sh" "${VERSION}" "${LINUX_BUILD_DIR}" "${LINUX_ARCH}" "${RELEASE_ROOT}"
"${SCRIPT_DIR}/zip_release_linux.sh" "${VERSION}" "${LINUX_ARCH}" "${RELEASE_ROOT}"

echo "Linux arm64 release package completed: OrbBle-linux-${LINUX_ARCH}-${VERSION}"
