#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_FILE="${SCRIPT_DIR}/OrbBleiOSDemo.xcodeproj"
XCFRAMEWORK_PATH="${SCRIPT_DIR}/../../xcframework/OrbBle.xcframework"
BUILD_DIR="${SCRIPT_DIR}/build"

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "This demo must be built on macOS with Xcode." >&2
  exit 1
fi

if [[ ! -d "${PROJECT_FILE}" ]]; then
  echo "Xcode project not found: ${PROJECT_FILE}" >&2
  exit 1
fi

if [[ ! -d "${XCFRAMEWORK_PATH}" ]]; then
  echo "XCFramework not found: ${XCFRAMEWORK_PATH}" >&2
  echo "If you are running from the source tree, stage it with ./stage_xcframework.sh first." >&2
  exit 1
fi

if ! command -v xcodebuild >/dev/null 2>&1; then
  echo "xcodebuild was not found in PATH." >&2
  exit 1
fi

rm -rf "${BUILD_DIR}"

xcodebuild \
  -project "${PROJECT_FILE}" \
  -scheme "OrbBleiOSDemo" \
  -configuration Debug \
  -sdk iphonesimulator \
  -destination "generic/platform=iOS Simulator" \
  -derivedDataPath "${BUILD_DIR}" \
  CODE_SIGNING_ALLOWED=NO \
  build

echo "iOS Swift demo build completed: ${BUILD_DIR}"
