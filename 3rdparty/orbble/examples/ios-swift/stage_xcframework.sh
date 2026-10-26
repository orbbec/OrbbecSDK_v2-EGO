#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SOURCE_XCFRAMEWORK="${1:-}"
TARGET_ROOT="${SCRIPT_DIR}/../../xcframework"
TARGET_XCFRAMEWORK="${TARGET_ROOT}/OrbBle.xcframework"

if [[ -z "${SOURCE_XCFRAMEWORK}" ]]; then
  echo "Usage: $0 /absolute/path/to/OrbBle.xcframework" >&2
  exit 1
fi

if [[ ! -d "${SOURCE_XCFRAMEWORK}" ]]; then
  echo "XCFramework source path not found: ${SOURCE_XCFRAMEWORK}" >&2
  exit 1
fi

rm -rf "${TARGET_XCFRAMEWORK}"
mkdir -p "${TARGET_ROOT}"
cp -R "${SOURCE_XCFRAMEWORK}" "${TARGET_XCFRAMEWORK}"

echo "Staged XCFramework: ${TARGET_XCFRAMEWORK}"
