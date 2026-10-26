#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/release_version.sh"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

VERSION="$(resolve_release_version "${1:-}")"
LINUX_ARCH="${2:-x64}"
RELEASE_ROOT="${3:-release}"

if [[ "${RELEASE_ROOT}" != /* ]]; then
  RELEASE_ROOT="${PROJECT_ROOT}/${RELEASE_ROOT}"
fi

PACKAGE_DIR="${RELEASE_ROOT}/OrbBle-linux-${LINUX_ARCH}-${VERSION}"
ZIP_PATH="${PACKAGE_DIR}.zip"

if [[ ! -d "${PACKAGE_DIR}" ]]; then
  echo "Release directory not found: ${PACKAGE_DIR}" >&2
  exit 1
fi

rm -f "${ZIP_PATH}"

if command -v zip >/dev/null 2>&1; then
  (
    cd "${RELEASE_ROOT}"
    zip -rq "${ZIP_PATH}" "OrbBle-linux-${LINUX_ARCH}-${VERSION}"
  )
elif command -v tar >/dev/null 2>&1; then
  (
    cd "${RELEASE_ROOT}"
    tar -a -c -f "${ZIP_PATH}" "OrbBle-linux-${LINUX_ARCH}-${VERSION}"
  )
else
  PYTHON_BIN=""
  if command -v python3 >/dev/null 2>&1 && [[ -x "$(command -v python3)" ]]; then
    PYTHON_BIN="$(command -v python3)"
  elif command -v python >/dev/null 2>&1 && [[ -x "$(command -v python)" ]]; then
    PYTHON_BIN="$(command -v python)"
  fi

  if [[ -z "${PYTHON_BIN}" ]]; then
    echo "No zip, tar, python3, or python command is available for packaging." >&2
    exit 1
  fi

  (
    cd "${RELEASE_ROOT}"
    "${PYTHON_BIN}" - <<'PY' "OrbBle-linux-${LINUX_ARCH}-${VERSION}" "${ZIP_PATH}"
import os
import sys
import zipfile

folder = sys.argv[1]
zip_path = sys.argv[2]

with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
    for root, _, files in os.walk(folder):
        for name in files:
            full_path = os.path.join(root, name)
            zf.write(full_path, full_path)
PY
  )
fi

echo "ZIP package created: ${ZIP_PATH}"
