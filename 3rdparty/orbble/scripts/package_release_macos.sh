#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/release_version.sh"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

VERSION="$(resolve_release_version "${1:-}")"
MACOS_BUILD_DIR="${2:-build/macos}"
MACOS_ARCH="${3:-$(uname -m)}"
BUILD_TYPE="${4:-Release}"
RELEASE_ROOT="${5:-release}"
MACOS_CODESIGN_IDENTITY="${ORBBLE_MACOS_CODESIGN_IDENTITY:--}"

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "macOS release packaging must be run on macOS." >&2
  exit 1
fi

if [[ "${MACOS_BUILD_DIR}" != /* ]]; then
  MACOS_BUILD_DIR="${PROJECT_ROOT}/${MACOS_BUILD_DIR}"
fi

if [[ "${RELEASE_ROOT}" != /* ]]; then
  RELEASE_ROOT="${PROJECT_ROOT}/${RELEASE_ROOT}"
fi

HEADER_DIR="${PROJECT_ROOT}/include/OrbBle"
README_FILE="${PROJECT_ROOT}/README.md"
VENDOR_ROOT="${PROJECT_ROOT}/src/vendor/orbble"
PACKAGE_DIR="${RELEASE_ROOT}/OrbBle-macos-${MACOS_ARCH}-${VERSION}"
STAGING_DIR="${PACKAGE_DIR}/.install-staging"
PLATFORM_DOC_DIR="${PROJECT_ROOT}/docs/platform"
MACOS_GUIDE_FILE="${PLATFORM_DOC_DIR}/macos/OrbBleMacOS开发指引.md"

ensure_file() {
  local path="$1"
  if [[ ! -f "${path}" ]]; then
    echo "Required file not found: ${path}" >&2
    exit 1
  fi
}

copy_file() {
  local src="$1"
  local dst="$2"
  ensure_file "${src}"
  mkdir -p "$(dirname "${dst}")"
  cp -f "${src}" "${dst}"
}

copy_file_optional() {
  local src="$1"
  local dst="$2"
  if [[ -f "${src}" ]]; then
    mkdir -p "$(dirname "${dst}")"
    cp -f "${src}" "${dst}"
  fi
}

copy_directory() {
  local src="$1"
  local dst="$2"
  if [[ ! -d "${src}" ]]; then
    echo "Required directory not found: ${src}" >&2
    exit 1
  fi
  mkdir -p "$(dirname "${dst}")"
  rm -rf "${dst}"
  ditto "${src}" "${dst}"
}

write_text_file() {
  local path="$1"
  mkdir -p "$(dirname "${path}")"
  cat > "${path}"
}

sign_path_if_present() {
  local path="$1"
  if [[ -n "${MACOS_CODESIGN_IDENTITY}" ]] && command -v codesign >/dev/null 2>&1 && [[ -e "${path}" ]]; then
    codesign --force --sign "${MACOS_CODESIGN_IDENTITY}" "${path}"
  fi
}

if [[ ! -d "${MACOS_BUILD_DIR}" ]]; then
  echo "macOS build directory was not found: ${MACOS_BUILD_DIR}" >&2
  exit 1
fi

ensure_file "${HEADER_DIR}/orbble.h"
ensure_file "${HEADER_DIR}/OrbBleObjC.h"
ensure_file "${README_FILE}"

rm -rf "${PACKAGE_DIR}"
mkdir -p "${STAGING_DIR}"

cmake --install "${MACOS_BUILD_DIR}" --config "${BUILD_TYPE}" --prefix "${STAGING_DIR}"

MACOS_LIBRARY="${STAGING_DIR}/lib/libOrbBle.dylib"
ensure_file "${MACOS_LIBRARY}"

mkdir -p "${PACKAGE_DIR}"
copy_file "${MACOS_LIBRARY}" "${PACKAGE_DIR}/lib/libOrbBle.dylib"
copy_file "${HEADER_DIR}/orbble.h" "${PACKAGE_DIR}/include/OrbBle/orbble.h"
copy_file "${HEADER_DIR}/OrbBleObjC.h" "${PACKAGE_DIR}/include/OrbBle/OrbBleObjC.h"
copy_file "${README_FILE}" "${PACKAGE_DIR}/docs/PROJECT_README.md"
copy_file_optional "${MACOS_GUIDE_FILE}" "${PACKAGE_DIR}/docs/OrbBleMacOS开发指引.md"
copy_file "${PROJECT_ROOT}/examples/OrbBleDemo.cpp" "${PACKAGE_DIR}/examples/OrbBleDemo.cpp"
copy_file "${PROJECT_ROOT}/examples/OrbBleScanDemo.cpp" "${PACKAGE_DIR}/examples/OrbBleScanDemo.cpp"
copy_file "${PROJECT_ROOT}/examples/MultiDeviceWifiConfigDemo.cpp" \
  "${PACKAGE_DIR}/examples/MultiDeviceWifiConfigDemo.cpp"

if [[ -f "${STAGING_DIR}/bin/OrbBleDemo" ]]; then
  copy_file "${STAGING_DIR}/bin/OrbBleDemo" "${PACKAGE_DIR}/bin/OrbBleDemo"
fi
if [[ -f "${STAGING_DIR}/bin/OrbBleScanDemo" ]]; then
  copy_file "${STAGING_DIR}/bin/OrbBleScanDemo" "${PACKAGE_DIR}/bin/OrbBleScanDemo"
fi
if [[ -f "${STAGING_DIR}/bin/MultiDeviceWifiConfigDemo" ]]; then
  copy_file "${STAGING_DIR}/bin/MultiDeviceWifiConfigDemo" "${PACKAGE_DIR}/bin/MultiDeviceWifiConfigDemo"
fi

if [[ -d "${STAGING_DIR}/OrbBleMacOSDemo.app" ]]; then
  copy_directory "${STAGING_DIR}/OrbBleMacOSDemo.app" "${PACKAGE_DIR}/OrbBleMacOSDemo.app"
fi

sign_path_if_present "${PACKAGE_DIR}/lib/libOrbBle.dylib"
sign_path_if_present "${PACKAGE_DIR}/bin/OrbBleDemo"
sign_path_if_present "${PACKAGE_DIR}/bin/OrbBleScanDemo"
sign_path_if_present "${PACKAGE_DIR}/bin/MultiDeviceWifiConfigDemo"
sign_path_if_present "${PACKAGE_DIR}/OrbBleMacOSDemo.app"

write_text_file "${PACKAGE_DIR}/examples/build_macos.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PACKAGE_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
OUTPUT_DIR="${SCRIPT_DIR}/build"

if [[ -z "${MACOS_CODESIGN_IDENTITY:-}" ]]; then
  MACOS_CODESIGN_IDENTITY="${ORBBLE_MACOS_CODESIGN_IDENTITY:--}"
fi

mkdir -p "${OUTPUT_DIR}"

write_bluetooth_plist() {
  local plist_path="$1"
  local executable_name="$2"
  local bundle_identifier="$3"

  cat > "${plist_path}" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleExecutable</key>
    <string>${executable_name}</string>
    <key>CFBundleIdentifier</key>
    <string>${bundle_identifier}</string>
    <key>CFBundleInfoDictionaryVersion</key>
    <string>6.0</string>
    <key>CFBundleName</key>
    <string>${executable_name}</string>
    <key>NSBluetoothAlwaysUsageDescription</key>
    <string>OrbBle uses Bluetooth to scan for and connect to nearby BLE devices.</string>
</dict>
</plist>
PLIST
}

sign_demo() {
  local output_file="$1"

  if command -v codesign >/dev/null 2>&1 && [[ -n "${MACOS_CODESIGN_IDENTITY}" ]]; then
    codesign --force --sign "${MACOS_CODESIGN_IDENTITY}" "${output_file}"
  fi
}

compile_demo() {
  local source_file="$1"
  local output_file="$2"
  local bundle_identifier="$3"
  local executable_name
  local plist_path

  executable_name="$(basename "${output_file}")"
  plist_path="${OUTPUT_DIR}/${executable_name}.Info.plist"
  write_bluetooth_plist "${plist_path}" "${executable_name}" "${bundle_identifier}"

  xcrun clang++ "${source_file}" \
    -std=c++17 \
    -I"${PACKAGE_ROOT}/include" \
    -L"${PACKAGE_ROOT}/lib" \
    -Wl,-rpath,@loader_path/../../lib \
    -Wl,-sectcreate,__TEXT,__info_plist,"${plist_path}" \
    -lOrbBle \
    -framework Foundation \
    -framework CoreBluetooth \
    -o "${output_file}"

  sign_demo "${output_file}"
}

compile_demo "${SCRIPT_DIR}/OrbBleDemo.cpp" "${OUTPUT_DIR}/OrbBleDemo" "com.orbble.OrbBleDemo"
compile_demo "${SCRIPT_DIR}/OrbBleScanDemo.cpp" "${OUTPUT_DIR}/OrbBleScanDemo" "com.orbble.OrbBleScanDemo"
compile_demo "${SCRIPT_DIR}/MultiDeviceWifiConfigDemo.cpp" "${OUTPUT_DIR}/MultiDeviceWifiConfigDemo" "com.orbble.MultiDeviceWifiConfigDemo"

echo "Demo build completed: ${OUTPUT_DIR}/OrbBleDemo"
echo "Scan demo build completed: ${OUTPUT_DIR}/OrbBleScanDemo"
echo "Multi-device Wi-Fi configuration demo build completed: ${OUTPUT_DIR}/MultiDeviceWifiConfigDemo"
EOF
chmod +x "${PACKAGE_DIR}/examples/build_macos.sh"

write_text_file "${PACKAGE_DIR}/examples/run_demo.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export DYLD_LIBRARY_PATH="${SCRIPT_DIR}/../lib:${DYLD_LIBRARY_PATH:-}"
"${SCRIPT_DIR}/build/OrbBleDemo" "$@"
EOF
chmod +x "${PACKAGE_DIR}/examples/run_demo.sh"

write_text_file "${PACKAGE_DIR}/examples/run_scan_demo.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export DYLD_LIBRARY_PATH="${SCRIPT_DIR}/../lib:${DYLD_LIBRARY_PATH:-}"
"${SCRIPT_DIR}/build/OrbBleScanDemo" "$@"
EOF
chmod +x "${PACKAGE_DIR}/examples/run_scan_demo.sh"

write_text_file "${PACKAGE_DIR}/examples/run_multi_device_wifi_config_demo.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export DYLD_LIBRARY_PATH="${SCRIPT_DIR}/../lib:${DYLD_LIBRARY_PATH:-}"
"${SCRIPT_DIR}/build/MultiDeviceWifiConfigDemo" "$@"
EOF
chmod +x "${PACKAGE_DIR}/examples/run_multi_device_wifi_config_demo.sh"

write_text_file "${PACKAGE_DIR}/meta/VERSION.txt" <<EOF
${VERSION}
EOF
write_text_file "${PACKAGE_DIR}/meta/ARCHITECTURE.txt" <<EOF
${MACOS_ARCH}
EOF

rm -rf "${STAGING_DIR}"

echo "macOS release package created: ${PACKAGE_DIR}"







