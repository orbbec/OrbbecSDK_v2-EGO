#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/release_version.sh"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

VERSION="$(resolve_release_version "${1:-}")"
LINUX_BUILD_DIR="${2:-build/linux}"
LINUX_ARCH="${3:-x64}"
RELEASE_ROOT="${4:-release}"

if [[ "${LINUX_BUILD_DIR}" != /* ]]; then
  LINUX_BUILD_DIR="${PROJECT_ROOT}/${LINUX_BUILD_DIR}"
fi

if [[ "${RELEASE_ROOT}" != /* ]]; then
  RELEASE_ROOT="${PROJECT_ROOT}/${RELEASE_ROOT}"
fi

HEADER_FILE="${PROJECT_ROOT}/include/OrbBle/orbble.h"
README_FILE="${PROJECT_ROOT}/README.md"
VENDOR_ROOT="${PROJECT_ROOT}/src/vendor/orbble"
VENDOR_VERSION_FILE="${VENDOR_ROOT}/VERSION"
PLATFORM_DOC_DIR="${PROJECT_ROOT}/docs/platform"
LINUX_GUIDE_FILE="${PLATFORM_DOC_DIR}/linux/OrbBleLinux开发指引.md"

# The CMake option set routes libraries into <build>/lib and runtime outputs
# into <build>/bin; flat build roots are accepted as a fallback.
resolve_build_artifact() {
  local relative_new="$1"
  local relative_flat="$2"
  if [[ -f "${LINUX_BUILD_DIR}/${relative_new}" ]]; then
    printf '%s\n' "${LINUX_BUILD_DIR}/${relative_new}"
  elif [[ -f "${LINUX_BUILD_DIR}/${relative_flat}" ]]; then
    printf '%s\n' "${LINUX_BUILD_DIR}/${relative_flat}"
  else
    printf '%s\n' ""
  fi
}

LINUX_SHARED_LIB="$(resolve_build_artifact "lib/libOrbBle.so" "libOrbBle.so")"
LINUX_DEMO="$(resolve_build_artifact "bin/OrbBleDemo" "OrbBleDemo")"
LINUX_SCAN_DEMO="$(resolve_build_artifact "bin/OrbBleScanDemo" "OrbBleScanDemo")"
LINUX_MULTI_DEVICE_WIFI_CONFIG_DEMO="$(resolve_build_artifact "bin/MultiDeviceWifiConfigDemo" "MultiDeviceWifiConfigDemo")"
PACKAGE_DIR="${RELEASE_ROOT}/OrbBle-linux-${LINUX_ARCH}-${VERSION}"

VENDOR_VERSION="unknown"
if [[ -f "${VENDOR_VERSION_FILE}" ]]; then
  VENDOR_VERSION="$(tr -d '\r\n' < "${VENDOR_VERSION_FILE}")"
fi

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

write_executable_text_file() {
  local path="$1"
  write_text_file "${path}"
  chmod +x "${path}"
}

ensure_file "${HEADER_FILE}"
ensure_file "${README_FILE}"
ensure_file "${LINUX_SHARED_LIB}"

rm -rf "${PACKAGE_DIR}"
mkdir -p "${PACKAGE_DIR}"

copy_file "${HEADER_FILE}" "${PACKAGE_DIR}/include/OrbBle/orbble.h"
copy_file "${README_FILE}" "${PACKAGE_DIR}/docs/PROJECT_README.md"
copy_file_optional "${LINUX_GUIDE_FILE}" "${PACKAGE_DIR}/docs/OrbBleLinux开发指引.md"
copy_file "${LINUX_SHARED_LIB}" "${PACKAGE_DIR}/lib/libOrbBle.so"
copy_file "${PROJECT_ROOT}/examples/OrbBleDemo.cpp" "${PACKAGE_DIR}/examples/OrbBleDemo.cpp"
copy_file "${PROJECT_ROOT}/examples/OrbBleScanDemo.cpp" "${PACKAGE_DIR}/examples/OrbBleScanDemo.cpp"
copy_file "${PROJECT_ROOT}/examples/MultiDeviceWifiConfigDemo.cpp" \
  "${PACKAGE_DIR}/examples/MultiDeviceWifiConfigDemo.cpp"

if [[ -n "${LINUX_DEMO}" ]]; then
  copy_file "${LINUX_DEMO}" "${PACKAGE_DIR}/bin/OrbBleDemo"
fi
if [[ -n "${LINUX_SCAN_DEMO}" ]]; then
  copy_file "${LINUX_SCAN_DEMO}" "${PACKAGE_DIR}/bin/OrbBleScanDemo"
fi
if [[ -n "${LINUX_MULTI_DEVICE_WIFI_CONFIG_DEMO}" ]]; then
  copy_file "${LINUX_MULTI_DEVICE_WIFI_CONFIG_DEMO}" "${PACKAGE_DIR}/bin/MultiDeviceWifiConfigDemo"
fi

write_executable_text_file "${PACKAGE_DIR}/examples/build_linux.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PACKAGE_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
OUTPUT_DIR="${SCRIPT_DIR}/build"

mkdir -p "${OUTPUT_DIR}"

g++ "${SCRIPT_DIR}/OrbBleDemo.cpp" \
  -std=c++17 \
  -I"${PACKAGE_ROOT}/include" \
  -L"${PACKAGE_ROOT}/lib" \
  -Wl,-rpath,'$ORIGIN/../../lib' \
  -lOrbBle \
  -o "${OUTPUT_DIR}/OrbBleDemo"

g++ "${SCRIPT_DIR}/OrbBleScanDemo.cpp" \
  -std=c++17 \
  -I"${PACKAGE_ROOT}/include" \
  -L"${PACKAGE_ROOT}/lib" \
  -Wl,-rpath,'$ORIGIN/../../lib' \
  -lOrbBle \
  -o "${OUTPUT_DIR}/OrbBleScanDemo"

g++ "${SCRIPT_DIR}/MultiDeviceWifiConfigDemo.cpp" \
  -std=c++17 \
  -pthread \
  -I"${PACKAGE_ROOT}/include" \
  -L"${PACKAGE_ROOT}/lib" \
  -Wl,-rpath,'$ORIGIN/../../lib' \
  -lOrbBle \
  -o "${OUTPUT_DIR}/MultiDeviceWifiConfigDemo"

echo "Demo build completed: ${OUTPUT_DIR}/OrbBleDemo"
echo "Scan demo build completed: ${OUTPUT_DIR}/OrbBleScanDemo"
echo "Multi-device Wi-Fi configuration demo build completed: ${OUTPUT_DIR}/MultiDeviceWifiConfigDemo"
EOF

write_executable_text_file "${PACKAGE_DIR}/examples/run_demo.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export LD_LIBRARY_PATH="${SCRIPT_DIR}/../lib:${LD_LIBRARY_PATH:-}"
"${SCRIPT_DIR}/build/OrbBleDemo" "$@"
EOF

write_executable_text_file "${PACKAGE_DIR}/examples/run_scan_demo.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export LD_LIBRARY_PATH="${SCRIPT_DIR}/../lib:${LD_LIBRARY_PATH:-}"
"${SCRIPT_DIR}/build/OrbBleScanDemo" "$@"
EOF

write_executable_text_file "${PACKAGE_DIR}/examples/run_multi_device_wifi_config_demo.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export LD_LIBRARY_PATH="${SCRIPT_DIR}/../lib:${LD_LIBRARY_PATH:-}"
"${SCRIPT_DIR}/build/MultiDeviceWifiConfigDemo" "$@"
EOF

write_text_file "${PACKAGE_DIR}/docs/README.md" <<EOF
# OrbBle Linux 发布包说明

本发布包包含 \`OrbBle\` 的 Linux 发布产物。

内容如下：

- lib/libOrbBle.so
- include/OrbBle/orbble.h
- docs/PROJECT_README.md
- docs/LINUX_GUIDE.md
- examples/OrbBleDemo.cpp
- examples/OrbBleScanDemo.cpp
- examples/MultiDeviceWifiConfigDemo.cpp
- examples/build_linux.sh
- examples/run_demo.sh
- examples/run_scan_demo.sh
- examples/run_multi_device_wifi_config_demo.sh

可选内容：

- bin/OrbBleDemo
- bin/OrbBleScanDemo
- bin/MultiDeviceWifiConfigDemo

构建基线：

- OrbBle ${VERSION}
- vendored OrbBle ${VENDOR_VERSION}

随包 demo 当前支持：

- 按名称或地址扫描并连接设备
- characteristic 枚举、读取与写入
- 写入后轮询读取 / 延迟读取
- 写入后等待 notification / indication
- Wi-Fi 配网与 IP 请求
- 基于扫描快照的多设备并行连接与配网

只有在打包前已经构建过 demo 的情况下，才会携带 \`bin/OrbBleDemo\`。
源码构建、发布打包和 demo 运行方法见 \`docs/LINUX_GUIDE.md\`。
EOF

write_text_file "${PACKAGE_DIR}/docs/LINUX_GUIDE.md" <<EOF
# OrbBle Linux ${VERSION} 使用指引

本文档对应发布包 \`OrbBle-linux-${LINUX_ARCH}-${VERSION}\`。
本次 Linux 发布基于仓库当前 \`OrbBle ${VERSION}\` 和 vendored \`OrbBle ${VENDOR_VERSION}\` 生成。

## 发布包内容

- 共享库：\`lib/libOrbBle.so\`
- C 接口头文件：\`include/OrbBle/orbble.h\`
- 仓库说明：\`docs/PROJECT_README.md\`
- Linux 发布说明：\`docs/LINUX_GUIDE.md\`
- Linux 开发指引：\`docs/OrbBleLinux开发指引.md\`
- demo 源码：\`examples/OrbBleDemo.cpp\`
- 扫描 demo 源码：\`examples/OrbBleScanDemo.cpp\`
- 多设备配网 demo 源码：\`examples/MultiDeviceWifiConfigDemo.cpp\`
- demo 构建脚本：\`examples/build_linux.sh\`
- demo 运行脚本：\`examples/run_demo.sh\`
- 扫描 demo 运行脚本：\`examples/run_scan_demo.sh\`
- 多设备配网 demo 运行脚本：\`examples/run_multi_device_wifi_config_demo.sh\`

可选内容：

- 预编译 demo：\`bin/OrbBleDemo\`
- 预编译扫描 demo：\`bin/OrbBleScanDemo\`
- 预编译多设备配网 demo：\`bin/MultiDeviceWifiConfigDemo\`

说明：

- 预编译 demo 只有在打包前已经完成 Linux demo 构建时才会带出
- \`examples/\` 目录中的源码和脚本可直接在发布包内二次编译验证
- 完整 C API、状态码和命令行参数说明见 \`docs/PROJECT_README.md\` 与公开头文件

## 当前 Linux 版能力

库当前支持：

- 扫描 BLE 设备
- 按名称或地址连接
- 枚举 characteristic 能力
- \`read\` / \`write-request\` / \`write-command\`
- 写后轮询读
- 等待 notification / indication
- Wi-Fi 配网 \`OrbBle_ConfigureWifi()\`
- 请求设备 IP \`OrbBle_RequestIp()\`
- 基于扫描快照的多设备并行连接与 Wi-Fi 配网 \`OrbBle_ProvisionWifiBatch()\`
- 断开连接与错误查询

随包 demo 当前支持：

- \`--scan\`
- \`--read\`
- \`--write-request\`
- \`--write-command\`
- \`--write-request-poll-read\`
- \`--write-command-poll-read\`
- \`--write-request-read\`
- \`--write-command-read\`
- \`--write-request-notify\`
- \`--write-command-notify\`
- \`--write-request-notify-late\`
- \`--write-command-notify-late\`
- \`--configure-wifi\`
- \`--request-ip\`

## Linux 构建环境

建议环境：

- Ubuntu 20.04+ 或其他使用 BlueZ 的 Linux 发行版
- CMake 3.21+
- 支持 C++17 的 \`g++\`
- \`libdbus-1-dev\`（\`libbluetooth-dev\` 可选）
- 可用的系统 D-Bus / Bluetooth / BlueZ 服务

APT 示例：

\`\`\`bash
sudo apt update
sudo apt install -y build-essential cmake libdbus-1-dev
\`\`\`

## 从源码仓库构建

推荐使用 CMake 预设：

\`\`\`bash
cmake --preset linux
cmake --build --preset linux
ctest --preset linux
\`\`\`

或使用构建脚本：

\`\`\`bash
./scripts/build_linux.sh build/linux Release
\`\`\`

默认产物（构建目录内）：

- \`lib/libOrbBle.so\`
- \`bin/OrbBleDemo\`
- \`bin/OrbBleScanDemo\`
- \`bin/MultiDeviceWifiConfigDemo\`

## Linux 发布打包

仅生成发布目录：

\`\`\`bash
./scripts/package_release_linux.sh ${VERSION} build/linux ${LINUX_ARCH} release
\`\`\`

仅生成 ZIP：

\`\`\`bash
./scripts/zip_release_linux.sh ${VERSION} ${LINUX_ARCH} release
\`\`\`

一键完成目录和 ZIP：

\`\`\`bash
./scripts/make_release_linux.sh ${VERSION} build/linux ${LINUX_ARCH} release
\`\`\`

默认输出：

- \`release/OrbBle-linux-${LINUX_ARCH}-${VERSION}/\`
- \`release/OrbBle-linux-${LINUX_ARCH}-${VERSION}.zip\`

## 在发布包内验证 demo

如果发布包中已带 \`bin/OrbBleDemo\`，可直接运行：

\`\`\`bash
LD_LIBRARY_PATH="$(pwd)/lib:\${LD_LIBRARY_PATH:-}" ./bin/OrbBleDemo --scan 3000
\`\`\`

也可以直接使用发布包内源码重新编译 demo：

\`\`\`bash
chmod +x examples/build_linux.sh examples/run_demo.sh
./examples/build_linux.sh
./examples/run_demo.sh --scan 3000
./examples/run_scan_demo.sh
./examples/run_multi_device_wifi_config_demo.sh MyWiFi MyPassword
\`\`\`

命令示例：

\`\`\`bash
./examples/run_demo.sh --address AA:BB:CC:DD:EE:FF --read 0000fff0-0000-1000-8000-00805f9b34fb 0000fff1-0000-1000-8000-00805f9b34fb
./examples/run_demo.sh --address BE:EF:BE:EF:FC:84 --configure-wifi MyWiFi MyPassword 10000
./examples/run_demo.sh --address BE:EF:BE:EF:FC:84 --request-ip 10000
\`\`\`

## 说明

- demo 连接成功后会输出当前 MTU 和 characteristic 列表，便于确认 service UUID / characteristic UUID
- 如果扫描或连接失败，优先检查宿主机蓝牙状态、D-Bus / BlueZ 服务以及适配器权限
EOF

mkdir -p "${PACKAGE_DIR}/meta"
printf '%s\n' "${VERSION}" > "${PACKAGE_DIR}/meta/VERSION.txt"

echo "Linux release package created: ${PACKAGE_DIR}"
