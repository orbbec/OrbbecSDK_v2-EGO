#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/release_version.sh"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

VERSION="$(resolve_release_version "${1:-}")"
MACOS_ARCH="${2:-$(uname -m)}"
RELEASE_ROOT="${3:-release}"

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "macOS release zipping must be run on macOS." >&2
  exit 1
fi

if [[ "${RELEASE_ROOT}" != /* ]]; then
  RELEASE_ROOT="${PROJECT_ROOT}/${RELEASE_ROOT}"
fi

PACKAGE_NAME="OrbBle-macos-${MACOS_ARCH}-${VERSION}"
PACKAGE_DIR="${RELEASE_ROOT}/${PACKAGE_NAME}"
ZIP_PATH="${PACKAGE_DIR}.zip"

if [[ ! -d "${PACKAGE_DIR}" ]]; then
  echo "Release directory not found: ${PACKAGE_DIR}" >&2
  exit 1
fi

if ! command -v ditto >/dev/null 2>&1; then
  echo "ditto was not found in PATH." >&2
  exit 1
fi

rm -f "${ZIP_PATH}"
ditto -c -k --keepParent "${PACKAGE_DIR}" "${ZIP_PATH}"

echo "ZIP package created: ${ZIP_PATH}"
