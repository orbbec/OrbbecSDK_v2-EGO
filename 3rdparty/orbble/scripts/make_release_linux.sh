#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/release_version.sh"

VERSION="$(resolve_release_version "${1:-}")"
LINUX_BUILD_DIR="${2:-build/linux}"
LINUX_ARCH="${3:-x64}"
RELEASE_ROOT="${4:-release}"

"${SCRIPT_DIR}/package_release_linux.sh" "${VERSION}" "${LINUX_BUILD_DIR}" "${LINUX_ARCH}" "${RELEASE_ROOT}"
"${SCRIPT_DIR}/zip_release_linux.sh" "${VERSION}" "${LINUX_ARCH}" "${RELEASE_ROOT}"
