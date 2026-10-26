#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/release_version.sh"

VERSION="$(resolve_release_version "${1:-}")"
MACOS_BUILD_DIR="${2:-build/macos}"
MACOS_ARCH="${3:-$(uname -m)}"
BUILD_TYPE="${4:-Release}"
RELEASE_ROOT="${5:-release}"

bash "${SCRIPT_DIR}/package_release_macos.sh" "${VERSION}" "${MACOS_BUILD_DIR}" "${MACOS_ARCH}" "${BUILD_TYPE}" "${RELEASE_ROOT}"
bash "${SCRIPT_DIR}/zip_release_macos.sh" "${VERSION}" "${MACOS_ARCH}" "${RELEASE_ROOT}"
