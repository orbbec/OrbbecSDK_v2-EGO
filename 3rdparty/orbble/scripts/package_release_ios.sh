#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/release_version.sh"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

VERSION="$(resolve_release_version "${1:-}")"
DEVICE_BUILD_DIR="${2:-build/ios-iphoneos}"
SIMULATOR_BUILD_DIR="${3:-build/ios-iphonesimulator}"
BUILD_TYPE="${4:-Release}"
RELEASE_ROOT="${5:-release}"

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "iOS release packaging must be run on macOS." >&2
  exit 1
fi

if [[ "${DEVICE_BUILD_DIR}" != /* ]]; then
  DEVICE_BUILD_DIR="${PROJECT_ROOT}/${DEVICE_BUILD_DIR}"
fi

if [[ "${SIMULATOR_BUILD_DIR}" != /* ]]; then
  SIMULATOR_BUILD_DIR="${PROJECT_ROOT}/${SIMULATOR_BUILD_DIR}"
fi

if [[ "${RELEASE_ROOT}" != /* ]]; then
  RELEASE_ROOT="${PROJECT_ROOT}/${RELEASE_ROOT}"
fi

PUBLIC_HEADER_DIR="${PROJECT_ROOT}/include/OrbBle"
HEADER_FILE="${PUBLIC_HEADER_DIR}/orbble.h"
OBJC_HEADER_FILE="${PUBLIC_HEADER_DIR}/OrbBleObjC.h"
VENDOR_ROOT="${PROJECT_ROOT}/src/vendor/orbble"
PACKAGE_DIR="${RELEASE_ROOT}/OrbBle-ios-${VERSION}"
IOS_SWIFT_EXAMPLE_DIR="${PROJECT_ROOT}/examples/ios-swift"
PLATFORM_DOC_DIR="${PROJECT_ROOT}/docs/platform"
IOS_GUIDE_FILE="${PLATFORM_DOC_DIR}/ios/OrbBleiOS开发指引.md"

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

write_text_file() {
  local path="$1"
  mkdir -p "$(dirname "${path}")"
  cat > "${path}"
}

if ! command -v xcodebuild >/dev/null 2>&1; then
  echo "xcodebuild was not found in PATH." >&2
  exit 1
fi

if ! command -v xcrun >/dev/null 2>&1; then
  echo "xcrun was not found in PATH." >&2
  exit 1
fi

ensure_file "${HEADER_FILE}"
ensure_file "${OBJC_HEADER_FILE}"
ensure_file "${VENDOR_ROOT}/orbble/CMakeLists.txt"

# Build both SDKs from the root CMake project and stage the install output.
# The merge list is the actual target set of the current CMake option set: the
# public library plus its internal static dependencies, merged after
# cmake --install so the staged paths are the ones the install rules produce.
merge_and_install_sdk() {
  local build_dir="$1"
  local sdk_name="$2"
  local architectures="arm64"
  if [[ "${sdk_name}" == "iphonesimulator" ]]; then
    architectures="arm64;x86_64"
  fi

  # Keep stdout reserved for the merged archive path captured by the caller:
  # configure/build/install chatter goes to stderr.
  cmake -S "${PROJECT_ROOT}" -B "${build_dir}" -G Xcode \
    -DCMAKE_SYSTEM_NAME=iOS \
    "-DCMAKE_OSX_SYSROOT=${sdk_name}" \
    "-DCMAKE_OSX_ARCHITECTURES=${architectures}" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
    -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
    -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO \
    -DCMAKE_XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH=NO \
    -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
    -DORBBLE_BACKEND=vendor \
    -DORBBLE_VENDOR_ROOT="${VENDOR_ROOT}" \
    -DORBBLE_BUILD_CHECKS=OFF \
    -DORBBLE_BUILD_DEMO=OFF >&2
  cmake --build "${build_dir}" --config "${BUILD_TYPE}" --target OrbBle >&2
  cmake --install "${build_dir}" --config "${BUILD_TYPE}" --prefix "${build_dir}/stage" >&2

  # All private static dependencies that OrbBle links must enter the merged
  # archive; the install rule stages exactly this set for iOS.
  local vendor_config_suffix=""
  case "${BUILD_TYPE}" in
    Debug) vendor_config_suffix="-debug" ;;
    RelWithDebInfo) vendor_config_suffix="-relwithdebinfo" ;;
    MinSizeRel) vendor_config_suffix="-minsizerel" ;;
  esac
  local vendor_lib="${build_dir}/stage/lib/liborbble_vendor${vendor_config_suffix}.a"
  local merged_lib="${build_dir}/libOrbBle-${sdk_name}.a"
  local staged_lib
  for staged_lib in \
    "${build_dir}/stage/lib/libOrbBle.a" \
    "${build_dir}/stage/lib/liborbble_session.a" \
    "${build_dir}/stage/lib/liborbble_protocol.a" \
    "${build_dir}/stage/lib/liborbble_platform.a" \
    "${vendor_lib}"; do
    ensure_file "${staged_lib}"
  done

  rm -f "${merged_lib}"
  xcrun libtool -static -o "${merged_lib}" \
    "${build_dir}/stage/lib/libOrbBle.a" \
    "${build_dir}/stage/lib/liborbble_session.a" \
    "${build_dir}/stage/lib/liborbble_protocol.a" \
    "${build_dir}/stage/lib/liborbble_platform.a" \
    "${vendor_lib}"
  ensure_file "${merged_lib}"
  printf '%s\n' "${merged_lib}"
}

DEVICE_COMBINED_LIB="$(merge_and_install_sdk "${DEVICE_BUILD_DIR}" "iphoneos")"
SIMULATOR_COMBINED_LIB="$(merge_and_install_sdk "${SIMULATOR_BUILD_DIR}" "iphonesimulator")"

TEMP_DIR="$(mktemp -d)"
trap 'rm -rf "${TEMP_DIR}"' EXIT

HEADERS_ROOT="${TEMP_DIR}/headers"
mkdir -p "${HEADERS_ROOT}/OrbBle"
cp -f "${PUBLIC_HEADER_DIR}/"*.h "${HEADERS_ROOT}/OrbBle/"
write_text_file "${HEADERS_ROOT}/module.modulemap" <<'EOF'
module OrbBle {
  header "OrbBle/orbble.h"
  export *
  explicit module ObjC {
    requires objc
    header "OrbBle/OrbBleObjC.h"
    export *
  }
}
EOF

rm -rf "${PACKAGE_DIR}"
mkdir -p "${PACKAGE_DIR}/xcframework"

xcodebuild -create-xcframework \
  -library "${DEVICE_COMBINED_LIB}" -headers "${HEADERS_ROOT}" \
  -library "${SIMULATOR_COMBINED_LIB}" -headers "${HEADERS_ROOT}" \
  -output "${PACKAGE_DIR}/xcframework/OrbBle.xcframework"

copy_directory() {
  local src="$1"
  local dst="$2"
  if [[ ! -d "${src}" ]]; then
    echo "Required directory not found: ${src}" >&2
    exit 1
  fi
  mkdir -p "$(dirname "${dst}")"
  rm -rf "${dst}"
  cp -R "${src}" "${dst}"
}

copy_directory "${PUBLIC_HEADER_DIR}" "${PACKAGE_DIR}/include/OrbBle"
copy_file "${HEADERS_ROOT}/module.modulemap" "${PACKAGE_DIR}/include/module.modulemap"

copy_file_optional "${PROJECT_ROOT}/README.md" "${PACKAGE_DIR}/docs/PROJECT_README.md"
copy_file_optional "${IOS_GUIDE_FILE}" "${PACKAGE_DIR}/docs/OrbBleiOS开发指引.md"

if [[ ! -d "${IOS_SWIFT_EXAMPLE_DIR}" ]]; then
  echo "Required iOS Swift example directory not found: ${IOS_SWIFT_EXAMPLE_DIR}" >&2
  exit 1
fi
copy_directory "${IOS_SWIFT_EXAMPLE_DIR}" "${PACKAGE_DIR}/examples/ios-swift"

write_text_file "${PACKAGE_DIR}/docs/IOS_GUIDE.md" <<'EOF'
# OrbBle iOS 发布指南

本发布包包含：

- XCFramework：xcframework/OrbBle.xcframework
- C API 头文件：include/OrbBle/orbble.h
- Objective-C 封装头文件：include/OrbBle/OrbBleObjC.h
- module map：include/module.modulemap
- iOS 开发指引：`docs/OrbBleiOS开发指引.md`

## 平台要求

- macOS，且已安装 Xcode
- XCFramework 本身支持 iOS 13.0 或更高版本

## 集成步骤

1. 将 `xcframework/OrbBle.xcframework` 拖入你的 Xcode 工程。
2. 确保应用链接以下 Apple Framework：
   - Foundation.framework
   - CoreBluetooth.framework
3. 在应用的 Info.plist 中加入蓝牙权限说明：
   - `NSBluetoothAlwaysUsageDescription`

## iOS Swift 示例

发布包内含 `examples/ios-swift/` 示例工程，可执行 `examples/ios-swift/build_demo.sh` 验证打包后的 XCFramework。

## 说明

- XCFramework 由合并后的静态库构成：OrbBle + vendor 后端（协议 / 平台 / vendored 库）。
- 打包后的 C 头文件与 Windows、Linux、Android 发布版本使用同一套公共 API。
- Objective-C 封装是 iOS 专用薄包装，不改变公共 C ABI。
- 构建与打包入口：`scripts/package_release_ios.sh`（在 macOS 上执行）。
EOF

write_text_file "${PACKAGE_DIR}/meta/VERSION.txt" <<EOF
${VERSION}
EOF

echo "iOS release package created: ${PACKAGE_DIR}"
