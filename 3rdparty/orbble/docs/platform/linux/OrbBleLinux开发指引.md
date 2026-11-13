# OrbBle Linux 开发指引

本文面向需要在 Linux 平台集成、调试和发布 `OrbBle` 的开发者，说明 Linux 版如何构建、部署、扫描、连接双模设备、执行 Wi-Fi 配网、查询 IP、同步腕部蓝牙名称列表以及排查 BlueZ / btmon 问题。

Linux 版仍然对外提供统一的 `OrbBle` C ABI。应用侧应优先依赖 `include/OrbBle/orbble.h` 中的公共接口，不需要直接调用 OrbBle、BlueZ D-Bus 或 Linux Bluetooth socket API。

## 1. Linux 版能力概览

当前 Linux 版主要提供以下能力：

- 扫描附近 BLE 设备。
- 实时扫描（回调式，设备出现或更新时即时回调）。
- 获取设备名称、地址、RSSI 和是否可连接。
- 按设备地址或设备名称选择目标设备。
- 对双模设备优先使用 LE ATT socket 建立低功耗蓝牙连接。
- 查询连接状态和 MTU。
- 枚举当前 Linux 直连通道发现到的 protocol characteristic。
- 读取和写入固定 protocol characteristic。
- 订阅 Notify / Indicate 并等待一次特征值更新。
- 使用固定 `FFE0/FF03` Write 和 `FFE0/FF07` Notify 通道扫描 Wi-Fi 列表。
- 使用固定协议 helper 完成 Wi-Fi 配网。
- 配网后通过 BLE 查询设备 IP。
- 扫描快照与多设备批量配网（`OrbBle_CreateScanSnapshot()` / `OrbBle_ProvisionWifiBatch()`）。
- 使用固定 `FFE0/FF06` 通道同步腕部蓝牙名称列表。
- 断开连接并释放 Linux BLE 资源。
- 通过 `ORBBLE_DEBUG`、`ORBBLE_TRACE` 和 `btmon` 辅助定位问题。

需要注意：

- Linux 默认直连路径主要面向 Orb 固定配网协议，不是完整通用 GATT 浏览器。
- 默认直连路径要求设备暴露固定服务 `FFE0`。配网/IP 查询使用 `FF03`，Wi-Fi 列表扫描还需要 Notify 或 Indicate 特征 `FF07`，腕部蓝牙同步使用 `FF06`。
- Linux 直连 ATT 已支持 CCCD 订阅、Notify / Indicate 接收及 Indication Confirmation；配网和 IP 查询仍使用写后轮询读流程。
- 如果目标是普通 BLE 设备或需要完整 BlueZ GATT 枚举，需要显式开启 BlueZ fallback，但双模设备上无法保证一定走 LE bearer。

## 2. Linux 连接架构

Linux 版连接链路分为两层：

```text
应用 / demo
  -> OrbBle C API
    -> native Linux backend / BlueZ D-Bus：扫描、获取设备地址、名称、RSSI、connectable 和 address type
    -> AttChannel：通过 LE ATT L2CAP socket 执行固定 FFE0/FF03 协议
```

这样设计的原因是双模设备同时支持 BR/EDR 和 LE。BlueZ 的 `Device1.Connect()` 或 `bluetoothctl connect` 在双模设备上不能稳定保证选择 LE bearer，可能创建经典蓝牙连接，导致没有可用 GATT 服务。当前 Linux 主路径绕开 `Device1.Connect()`，直接连接 ATT CID，从而让本程序走低功耗蓝牙链路。

直连 ATT 连接成功后，典型日志如下：

```text
[OrbBle][...][linux-direct-att] trying LE ATT socket address=01:23:45:67:89:A0, address_types=public,random
[OrbBle][...][linux-direct-att] connected via LE ATT socket, direct_att=1, address=01:23:45:67:89:A0, address_type=public, att_mtu=128, payload_mtu=125, characteristic_count=1
```

其中：

- `address_types` 来自最近扫描结果，扫描未明确给出时会尝试 `public,random`。
- `att_mtu` 是 ATT 层协商 MTU。
- `payload_mtu` 是单次 ATT value payload 可用长度，等于 `att_mtu - 3`。
- `characteristic_count=1` 在默认直连路径上是正常现象，表示已发现固定 `FFE0/FF03` protocol characteristic。

## 3. 构建环境

建议 Linux 环境：

- Ubuntu 20.04+、Debian 11+ 或其他使用 BlueZ 的 Linux 发行版。
- CMake 3.20+。
- 支持 C++17 的 GCC 或 Clang。
- 可用的系统 D-Bus 和 BlueZ 服务。
- 本机蓝牙适配器支持 BLE Central。

Ubuntu / Debian 依赖安装示例：

```bash
sudo apt update
sudo apt install -y build-essential cmake pkg-config libdbus-1-dev libbluetooth-dev bluez bluetooth
```

依赖说明：

- `libdbus-1-dev`：OrbBle Linux backend 构建和访问 BlueZ D-Bus 需要。
- `libbluetooth-dev`：Linux 直连 ATT socket 使用 `<bluetooth/bluetooth.h>` 和 `<bluetooth/l2cap.h>`。
- `bluez` / `bluetooth`：提供 `bluetoothd`、`bluetoothctl`、`btmon` 等工具。

运行前建议确认蓝牙服务和适配器状态：

```bash
systemctl status bluetooth
bluetoothctl show
bluetoothctl power on
rfkill list bluetooth
```

如果普通用户运行时遇到 `Permission denied`、`Operation not permitted` 或 D-Bus 权限错误，先用 `sudo` 运行 demo 验证是否为权限问题。产品化部署时再按目标发行版策略配置 `bluetooth` 用户组、D-Bus policy、udev rule 或可执行文件 capability。

## 4. 从源码构建

原生 Linux 后端位于仓库内 `src/platform/linux`，无需额外初始化步骤。

构建命令：

```bash
./scripts/build_linux.sh build/linux Release
```

需要 C++17 时给脚本加 `--cxx17`（等价于 `ORBBLE_CXX_STANDARD=17`），会默认落到独立目录 `build/linux-native-cpp17`，避免复用默认标准的 CMake 缓存：

```bash
./scripts/build_linux.sh --cxx17
./scripts/build_linux.sh --cxx17 build/linux-cpp17 Release
# 或显式指定标准：--cxx-standard=11|14|17
```

等价的 CMake / 预设方式：

```bash
cmake --preset linux-cpp17
cmake --build --preset linux-cpp17
```

等价 CMake 命令：

```bash
cmake -S . -B build/linux -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux --config Release
```

默认产物：

```text
build/linux/libOrbBle.so
build/linux/OrbBleDemo
build/linux/OrbBleScanDemo
```

## 5. 发布包集成和部署

Linux 发布包最小内容通常包括：

```text
include/OrbBle/orbble.h
lib/libOrbBle.so
```

应用编译时需要：

- 将 `include/` 加入头文件搜索路径。
- 链接 `libOrbBle.so`。
- 在代码中包含 `OrbBle/orbble.h`。

CMake 集成示例：

```cmake
add_library(OrbBle SHARED IMPORTED)
set_target_properties(OrbBle PROPERTIES
    IMPORTED_LOCATION "/opt/orbble/lib/libOrbBle.so")
target_include_directories(OrbBle INTERFACE
    "/opt/orbble/include")

target_link_libraries(your_app PRIVATE OrbBle)
```

运行时需要让动态链接器找到共享库：

```bash
export LD_LIBRARY_PATH=/opt/orbble/lib:${LD_LIBRARY_PATH:-}
./your_app
```

也可以在应用构建时配置 rpath，例如将 `libOrbBle.so` 放到可执行文件同级目录并使用 `$ORIGIN`。

## 6. 发布打包

先完成 Linux 构建：

```bash
./scripts/build_linux.sh build/linux Release
```

生成发布目录和 ZIP：

```bash
./scripts/make_release_linux.sh 1.1.9 build/linux x64 release
```

只生成发布目录：

```bash
./scripts/package_release_linux.sh 1.1.9 build/linux x64 release
```

只生成 ZIP：

```bash
./scripts/zip_release_linux.sh 1.1.9 x64 release
```

发布包目录示例（节选，实际内容以打包脚本输出为准）：

```text
release/OrbBle-linux-x64-1.1.9/
  include/OrbBle/orbble.h
  lib/libOrbBle.so
  bin/OrbBleDemo                  （可选）
  bin/OrbBleScanDemo              （可选）
  docs/USER_GUIDE.md
  docs/LINUX_GUIDE.md
  docs/README.md
  examples/OrbBleDemo.cpp
  examples/OrbBleScanDemo.cpp
  examples/build_linux.sh
  examples/run_demo.sh
  examples/run_scan_demo.sh
```

## 7. 推荐分层

Linux 应用侧建议按以下方式组织代码：

```text
UI / command layer
  -> Linux provisioning workflow
    -> OrbBle wrapper
      -> OrbBle C API
        -> Linux BLE backend
```

各层职责：

- UI / command layer：收集用户输入、展示扫描结果、展示配网进度和错误。
- Linux provisioning workflow：编排扫描、连接、配网、IP 轮询和资源释放。
- OrbBle wrapper：封装 C API、错误文本、日志字段和线程边界。
- OrbBle C API：执行平台 BLE 操作和固定协议 helper。
- Linux BLE backend：内部使用 OrbBle/BlueZ 扫描，并使用 LE ATT socket 连接固定协议通道。

同一个 `OrbBleHandle` 上不要并发执行多个 BLE 操作。扫描、连接、配网和查询 IP 都可能阻塞，应放在后台线程执行。

## 8. 典型 Linux 配网流程

推荐调用顺序：

```text
创建 BLE session
  -> 扫描 BLE 设备
  -> 展示名称、地址、RSSI、connectable
  -> 用户选择目标设备
  -> 优先按地址连接
  -> Linux 内部复用最近扫描结果
  -> 直连 LE ATT socket
  -> 校验 MTU 和 FF03 characteristic
  -> 下发 Wi-Fi SSID 和密码
  -> 轮询查询设备 IP
  -> 断开 BLE 连接
  -> 使用 IP 进入后续业务流程
  -> 应用退出时销毁 BLE session
```

常用超时建议：

```text
BLE scan timeout: 3000-5000 ms
ConnectByAddress scan timeout: 5000 ms
Linux direct ATT socket connect timeout: 当前内部固定 8000 ms
Linux direct ATT transaction timeout: 当前内部固定 5000 ms
Wi-Fi provisioning timeout: 15000-30000 ms
IP single request timeout: 1000-5000 ms
IP total wait timeout: 30000 ms
IP poll interval: 1000 ms
```

`OrbBle_ConnectByAddress()` 和 `OrbBle_ConnectByName()` 的第三个参数按公共 API 定义表示扫描/找设备超时。Linux 直连 ATT socket 自身还有内部连接超时，用于等待 LE 链路建立和固定 GATT 通道发现。

## 9. 扫描 BLE 设备

扫描接口：

```c
OrbBleStatus OrbBle_ScanDevices(
    OrbBleHandle handle,
    int scan_timeout_ms,
    OrbBleDeviceInfo* items,
    size_t* item_count);
```

两阶段调用模式：

```c
size_t count = 0;
OrbBleStatus status = OrbBle_ScanDevices(handle, 5000, NULL, &count);
if (status != ORBBLE_STATUS_OK || count == 0) {
    return;
}

OrbBleDeviceInfo* devices =
    (OrbBleDeviceInfo*)malloc(sizeof(OrbBleDeviceInfo) * count);

status = OrbBle_ScanDevices(handle, 5000, devices, &count);
```

Linux 扫描建议：

- 优先展示 `is_connectable != 0` 的设备。
- 多设备环境中必须展示设备地址，避免同名设备混淆。
- 如果设备使用随机地址，扫描后应尽快连接，减少地址变化导致连接失败的概率。
- 用户从扫描列表选择目标后，优先调用 `OrbBle_ConnectByAddress()`。
- 当前实现会尽量复用最近扫描结果，避免选择设备后再次等待完整扫描周期。
- 库默认过滤掉无名称的广播设备；如需查看全部设备，设置环境变量 `ORBBLE_ALLOW_UNNAMED_SCAN_RESULTS=1`。

实时扫描（回调式）：

```c
OrbBleStatus OrbBle_ScanDevicesRealtime(
    OrbBleHandle handle,
    int scan_timeout_ms,
    OrbBleScanResultCallback callback,
    void* user_data,
    OrbBleDeviceInfo** out_items,
    size_t* out_item_count);
```

使用规则：

- 回调可能在库的后台工作线程中触发，必须快速返回；不要在回调内用同一个 handle 调用任何 `OrbBle_*` API。
- `out_items` 非 `NULL` 时，库在扫描结束后返回去重结果数组，必须用 `OrbBle_FreeMemory()` 释放；不需要结果数组时可传 `NULL`。
- 实时回调同样遵循默认的无名称设备过滤。
- demo 中可用 `./build/linux/OrbBleDemo --parallel [scan_timeout_ms] [connect_timeout_ms]` 体验实时扫描。

## 10. 连接双模设备并走低功耗模式

连接接口：

```c
OrbBleStatus OrbBle_ConnectByAddress(
    OrbBleHandle handle,
    const char* device_address,
    int scan_timeout_ms);

OrbBleStatus OrbBle_ConnectByName(
    OrbBleHandle handle,
    const char* device_name,
    int scan_timeout_ms);
```

Linux 双模设备推荐策略：

1. 先扫描，拿到目标设备的地址和 connectable 状态。
2. 优先按地址连接，不建议只按名称连接同名设备。
3. 连接前库内部会停止 BlueZ discovery，并清理旧连接。
4. 默认使用 Linux direct LE ATT socket 连接目标地址。
5. 直连成功后不依赖 BlueZ `Device1.Connect()` 的连接状态。

不推荐把 `bluetoothctl connect` 作为产品连接路径。它可能走 LE，也可能在双模设备上被 BlueZ 选择为 BR/EDR，不能作为“强制低功耗模式”的保证。

如果必须回退到旧 BlueZ D-Bus 连接路径，可显式开启：

```bash
export ORBBLE_LINUX_ALLOW_BLUEZ_CONNECT_FALLBACK=1
```

注意：

- 该 fallback 只应作为排查或兼容普通 BLE 设备的临时手段。
- 对双模设备，fallback 仍可能走 BR/EDR，不保证 LE。
- 如果看到 btmon 中出现 `HCI Command: Create Connection (0x01|0x0005)`，通常表示经典蓝牙 BR/EDR 连接路径被触发，不是当前推荐的直连 ATT 主路径。

## 11. 固定 GATT 协议通道

Linux 默认直连 ATT 路径会在连接后发现固定协议通道：

```text
service UUID:                        0000ffe0-0000-1000-8000-00805f9b34fb
Wi-Fi 配网 / IP 查询 characteristic: 0000ff03-0000-1000-8000-00805f9b34fb
腕部蓝牙同步 characteristic:         0000ff06-0000-1000-8000-00805f9b34fb
```

连接成功条件包括：

- LE ATT socket 建立成功。
- ATT MTU exchange 完成，或设备拒绝 MTU exchange 后继续使用默认 MTU。
- 找到 `FFE0` primary service。
- 配网/IP 查询流程找到 `FF03` characteristic。
- 腕部蓝牙同步流程找到 `FF06` characteristic。
- `FF03` 支持 read，并支持 write request 或 write command。
- `FF06` 支持 write request。

在 Linux 直连路径上：

- `OrbBle_GetMtu()` 返回直连 ATT payload MTU。
- `OrbBle_ListCharacteristics()` 刚连接后通常只返回 `FFE0/FF03`；其他 characteristic（如 `FF06`、`FF07`）会在对应流程中按需发现并缓存。
- `OrbBle_Read()`、`OrbBle_WriteRequest()`、`OrbBle_WriteCommand()` 支持访问任意 service / characteristic UUID：直连路径会对请求的 UUID 按需执行服务发现并缓存结果，连接时仅主动校验 `FFE0/FF03`。

### 腕部蓝牙同步

公共 helper：

```c
OrbBleStatus OrbBle_SyncWristBluetoothNames(
    OrbBleHandle handle,
    const char* const* device_names,
    size_t device_count);
```

调用示例：

```c
const char* names[] = {"Orb-Wrist-A", "Orb-Wrist-B"};
OrbBleStatus status =
    OrbBle_SyncWristBluetoothNames(handle, names, 2);
```

Linux direct ATT 路径会使用 `FFE0/FF06` 发送一次 Write Request。`device_count` 必须为 `1..8`，单个设备名必须为 `1..32` 个 UTF-8/ASCII 字节；成功返回 `ORBBLE_STATUS_OK` 表示设备接受该次写请求。若当前 MTU 不足以承载实际 payload，库会返回失败并在 `OrbBle_GetLastError()` 中写入所需 MTU 和当前 MTU。

### Wi-Fi 列表扫描

公共 helper：

```c
OrbBleStatus OrbBle_ScanWifi(
    OrbBleHandle handle,
    const char* ssid_prefix,
    uint16_t scan_time_seconds,
    uint16_t fragment_size,
    int timeout_ms,
    OrbBleWifiScanResult** results,
    size_t* result_count,
    uint8_t* device_status_code);
```

约束与行为：

- `scan_time_seconds` 有效范围为 `1..60` 秒，`fragment_size` 有效范围为 `8..509` 字节，`ssid_prefix` 为 `NULL`/空串（不筛选）或最长 16 字节且不含 NUL 的 UTF-8 前缀。
- 直连路径会先按需发现并订阅 `FF07`（Notify / Indicate 按 characteristic 属性选择），再在 `FF03` 上发起 Write Request，随后按 Fragment Index 重组连续的 Notify 分片。
- `timeout_ms <= 0` 时等待首片的时间为 `scan_time_seconds + 10` 秒，后续分片间隔超时为 1000 ms。
- 成功时 `results` 指向库分配的数组（空列表时为 `NULL` 且 `result_count == 0`），必须用 `OrbBle_FreeMemory()` 释放；SSID 顺序由设备端按 RSSI 降序返回，单条 SSID 最长 32 字节。
- 设备端返回非零状态码时返回 `ORBBLE_STATUS_REMOTE_ERROR`，同时写入 `device_status_code`；分片不符合长度、字段、SSID 边界或 UTF-8 约束时返回 `ORBBLE_STATUS_PROTOCOL_ERROR`。

调用示例：

```c
OrbBleWifiScanResult* results = NULL;
size_t result_count = 0;
uint8_t device_status_code = 0;
OrbBleStatus status = OrbBle_ScanWifi(handle, NULL, 2, 64, 0,
                                            &results, &result_count,
                                            &device_status_code);
if (status == ORBBLE_STATUS_OK) {
    for (size_t i = 0; i < result_count; ++i) {
        printf("SSID[%zu]: %s\n", i, results[i].ssid);
    }
    OrbBle_FreeMemory(results);
}
```

## 12. Wi-Fi 配网

推荐使用公共 helper：

```c
OrbBleStatus OrbBle_ConfigureWifi(
    OrbBleHandle handle,
    const char* ssid,
    const char* password,
    int timeout_ms,
    OrbBleWifiConfigResponse* response);
```

固定协议命令携带固定长度的 SSID 字段和 password 字段（完整字节布局见 `docs/protocol/BLE设备通信协议设计文档.md`）。

调用语义：

- `status == ORBBLE_STATUS_OK` 表示 BLE 写入、轮询读取和协议解析成功。
- `response.result == 0` 表示设备接受 Wi-Fi 配置。
- 设备接受 Wi-Fi 配置不代表已经连接路由器，也不代表已经拿到 IP。
- 日志中可以记录 SSID，但不要记录明文密码。

调用示例：

```c
OrbBleWifiConfigResponse response = {0};
OrbBleStatus status = OrbBle_ConfigureWifi(
    handle,
    "MyWiFi",
    "MyPassword",
    15000,
    &response);

if (status != ORBBLE_STATUS_OK) {
    // BLE 传输、超时或协议解析失败。
} else if (response.result != 0) {
    // 设备拒绝配网或设备端配网失败，原因见 response.reason。
} else {
    // 设备已接受 Wi-Fi 配置。
}
```

## 13. 查询设备 IP

配网请求成功后，继续通过 BLE 查询设备 IP：

```c
OrbBleStatus OrbBle_RequestIp(
    OrbBleHandle handle,
    int timeout_ms,
    OrbBleIpResponse* response);
```

固定协议命令无附加数据，设备返回结果码、IP 文本和原因文本（完整字节布局见 `docs/protocol/BLE设备通信协议设计文档.md`）。

推荐轮询逻辑：

```c
for (int i = 0; i < 30; ++i) {
    OrbBleIpResponse response = {0};
    OrbBleStatus status = OrbBle_RequestIp(handle, 1000, &response);

    if (status != ORBBLE_STATUS_OK) {
        break;
    }

    if (response.result == ORBBLE_IP_RESULT_SUCCESS &&
        response.ip[0] != '\0') {
        printf("Device IP: %s\n", response.ip);
        break;
    }

    sleep(1);
}
```

成功条件：

```c
response.result == ORBBLE_IP_RESULT_SUCCESS && response.ip[0] != '\0'
```

如果长时间无法获取 IP，优先排查：

- Wi-Fi SSID 或密码是否正确。
- 设备是否支持目标 Wi-Fi 频段和加密方式。
- 路由器 DHCP 是否给设备分配 IP。
- 设备是否持续返回 `CONFIGURING` 或 `CONFIGURE_FAILED`。
- 配网后设备是否重启、切换工作模式或关闭 BLE 广播。

## 14. 多设备批量配网（扫描快照 + 批量配网）

需要同时给多台设备配网时，可以使用扫描快照和批量配网接口，避免逐台串行“扫描-连接-下发 Wi-Fi 配置-轮询 IP”。完整用法可参考 `examples/MultiDeviceWifiConfigDemo.cpp`。

### 14.1 扫描快照

`OrbBle_CreateScanSnapshot()` 执行一次扫描并保留平台原生外设对象，供多个独立连接会话直接复用：

```c
OrbBleStatus OrbBle_CreateScanSnapshot(
    int scan_timeout_ms,
    OrbBleScanSnapshot* out_snapshot);

OrbBleStatus OrbBle_GetScanSnapshotDevices(
    OrbBleScanSnapshot snapshot,
    OrbBleDeviceInfo* items,
    size_t* item_count);

OrbBleStatus OrbBle_RefreshScanSnapshot(
    OrbBleScanSnapshot snapshot,
    int scan_timeout_ms,
    size_t* refreshed_count,
    size_t* missing_count);

OrbBleStatus OrbBle_ConnectFromScanSnapshot(
    OrbBleHandle handle,
    OrbBleScanSnapshot snapshot,
    size_t device_index);

void OrbBle_DestroyScanSnapshot(OrbBleScanSnapshot snapshot);
```

行为说明：

- `GetScanSnapshotDevices()` 使用与 `OrbBle_ScanDevices()` 相同的两阶段调用模式；设备索引在快照生命周期内稳定。
- `RefreshScanSnapshot()` 重新扫描并按蓝牙地址合并：扫到的未占用条目被刷新，扫不到的条目保留（标记为 stale）以支持直连，已占用条目不会被替换，也不会新增条目。
- `ConnectFromScanSnapshot()` 直接连接快照中的设备，不触发二次扫描；同一地址的快照设备同一时间只能被一个已连接会话使用，断开或销毁 handle 后释放。
- 所有使用该快照的会话和批量操作结束后，再调用 `OrbBle_DestroyScanSnapshot()`；传 `NULL` 是允许的。

### 14.2 批量配网接口

```c
typedef enum OrbBleBatchProvisionState {
    ORBBLE_BATCH_PROVISION_QUEUED = 0,
    ORBBLE_BATCH_PROVISION_CONNECTING = 1,
    ORBBLE_BATCH_PROVISION_PROVISIONING = 2,
    ORBBLE_BATCH_PROVISION_SUCCEEDED = 3,
    ORBBLE_BATCH_PROVISION_FAILED = 4,
    ORBBLE_BATCH_PROVISION_REQUESTING_IP = 5
} OrbBleBatchProvisionState;

typedef struct OrbBleBatchProvisionRequest {
    const size_t* device_indices;        /* 选中设备索引，每个最多出现一次 */
    size_t device_count;                 /* device_indices 条目数 */
    const char* ssid;
    const char* password;
} OrbBleBatchProvisionRequest;

typedef void (*OrbBleBatchProvisionCallback)(
    const OrbBleBatchProvisionResult* result,
    void* user_data);

OrbBleStatus OrbBle_ProvisionWifiBatch(
    OrbBleScanSnapshot snapshot,
    const OrbBleBatchProvisionRequest* request,
    OrbBleBatchProvisionResult* out_results,   /* 容量须 >= device_count */
    size_t* out_result_count,                     /* 返回后 = 实际写入数；早退时置 0 */
    OrbBleBatchProvisionCallback callback,     /* 可传 NULL */
    void* user_data);
```

每个设备的结果通过 `OrbBleBatchProvisionResult` 上报，包含 `device_index`、扫描时的设备信息、`state`、终态 `status`、Wi-Fi 配置响应的 `wifi_result` 与 `reason`、各阶段耗时（`queue/connect/configure/total_elapsed_ms`），以及 IP 查询结果的 `ip_result`、`ip` 和 `ip_elapsed_ms`。

调用语义：

- 该调用阻塞直到所有选中设备到达终态；仅当全部设备成功时才返回 `ORBBLE_STATUS_OK`，逐设备权威结果写入 `out_results`（按 `device_indices` 顺序），回调只是过程通知。
- `out_results` 容量不足时返回 `ORBBLE_STATUS_BUFFER_TOO_SMALL`，不做任何配网；传 `NULL` 表示只依赖回调（`out_result_count` 仍会收到设备数）。参数校验失败的早退路径会把 `*out_result_count` 置 0，`out_results` 保持原样。
- 回调会在批量工作线程上并发触发，必须快速返回，不要在回调中阻塞。
- Linux 上并发恒为 1：单工作线程先完成所有连接和 Wi-Fi 配置下发（已接受的连接被保留），全部 setup 任务结束后统一轮询 IP；共享的 30 秒 IP 窗口在全局 setup 屏障后开始，首轮会等待每台设备的 Wi-Fi 配置接受时间满 3 秒。轮询线程切换设备时，前后两次查询之间至少间隔 100 ms。
- 连接失败按库内常量重试 3 次（不可配置），重试可能触发合并重扫。
- 30 秒窗口只限制新的 IP 查询；窗口截止前已发起的查询保留完整 5 秒事务超时，其结果即使晚于窗口到期也会被处理。每台设备保留独立退避策略，结束后立即清理连接。
- 进入过 CONNECTING 的设备在终态回调前都会被显式断开并销毁会话，连接失败时也是如此。

调用示例：

```c
size_t selected[] = {0, 1, 2};
OrbBleBatchProvisionRequest request = {0};
request.device_indices = selected;
request.device_count = 3;
request.ssid = "MyWiFi";
request.password = "MyPassword";

OrbBleBatchProvisionResult results[3];
size_t result_count = 3;

status = OrbBle_ProvisionWifiBatch(
    snapshot, &request, results, &result_count, BatchProvisionCallback, NULL);
```

## 15. demo 运行

构建后先配置运行库路径：

```bash
export LD_LIBRARY_PATH="$PWD/build/linux:${LD_LIBRARY_PATH:-}"
```

扫描设备：

```bash
./build/linux/OrbBleDemo --scan 5000
```

按地址连接并打印 MTU / characteristic：

```bash
ORBBLE_DEBUG=1 ./build/linux/OrbBleDemo --address 01:23:45:67:89:A0
```

按地址配网并等待 IP：

```bash
ORBBLE_DEBUG=1 ./build/linux/OrbBleDemo \
  --address 01:23:45:67:89:A0 \
  --configure-wifi-request-ip "MyWiFi" "MyPassword" 30000
```

只请求 IP：

```bash
ORBBLE_DEBUG=1 ./build/linux/OrbBleDemo \
  --address 01:23:45:67:89:A0 \
  --request-ip 5000
```

扫描设备侧 Wi-Fi 列表：

```bash
ORBBLE_DEBUG=1 ./build/linux/OrbBleDemo \
  --address 01:23:45:67:89:A0 \
  --scan-wifi "Office" 10000
```

`--scan-wifi` 的 SSID 前缀和超时可省略；传空字符串 `""` 表示不筛选前缀、只设置超时。

如果需要完整 OrbBle 扫描输出，可运行：

```bash
./build/linux/OrbBleScanDemo
```

## 16. 日志和环境变量

关键环境变量：

```text
ORBBLE_DEBUG=1
  打开关键诊断日志。推荐日常联调使用。

ORBBLE_TRACE=1
  打开独立的 trace 日志（与 `ORBBLE_DEBUG` 是两个相互独立的开关，只开 TRACE 时看不到 DEBUG 级日志；深度排查时建议两者同时设置），包括 OrbBle/BlueZ 状态、扫描复用、连接轮询等。

ORBBLE_LOG_FILE=/tmp/orbble.log
  将 OrbBle 诊断日志追加写入文件。

ORBBLE_LINUX_BACKEND=orbbluez
  使用 OrbBle 默认的新 OrbBluez backend。默认即为该路径。

ORBBLE_LINUX_BACKEND=legacy
  切换到 OrbBle legacy BlueZ backend，仅用于兼容性排查。

ORBBLE_LINUX_SCAN_TRANSPORT=auto
  Linux 扫描默认使用 `le` transport。设置为 `auto` 后，扫描行为更接近 `bluetoothctl scan on`，适合排查某些双模设备只能在 auto discovery 下稳定出现的场景。

ORBBLE_LINUX_ALLOW_BLUEZ_CONNECT_FALLBACK=1
  允许直连 ATT 失败后尝试旧 BlueZ D-Bus connect fallback。

ORBBLE_LINUX_ALLOW_BLUETOOTHCTL_FALLBACK=1
  在 BlueZ fallback 路径内部再尝试 `bluetoothctl connect` 兜底。仅用于排查，不建议在产品中开启。

ORBBLE_LINUX_HANDLE_CACHE=0
  关闭直连路径的 GATT handle 缓存。缓存默认开启，目录为 `$XDG_CACHE_HOME/orbble` 或 `~/.cache/orbble`；失效的 handle 会被自动刷新重试。

ORBBLE_LINUX_HANDLE_CACHE_DIR=/path/to/dir
  覆盖 GATT handle 缓存目录。
```

推荐联调命令：

```bash
ORBBLE_DEBUG=1 \
ORBBLE_LOG_FILE=/tmp/orbble.log \
./build/linux/OrbBleDemo --address 01:23:45:67:89:A0 --request-ip 5000
```

需要观察扫描复用、BlueZ 对象状态或 OrbBle verbose 日志时再打开：

```bash
ORBBLE_TRACE=1 ./build/linux/OrbBleDemo --scan 5000
```

`ORBBLE_TRACE=1` 日志量较大，不建议在正式产品默认开启。

## 17. btmon 验证

在另一个终端先启动：

```bash
sudo btmon
```

再运行 demo 连接设备。直连 LE ATT 主路径下，btmon 中应重点看到：

```text
LE Create Connection 或 LE Extended Create Connection
LE Connection Complete
ATT Exchange MTU Request / Response
ATT Read By Group Type Request / Response
ATT Read By Type Request / Response
ATT Write Request 或 ATT Write Command
ATT Read Request / Response
```

如果看到以下内容，需要结合日志判断是否走到了非推荐路径：

```text
HCI Command: Create Connection (0x01|0x0005)
HCI Command: Read Remote Supported Features (0x01|0x001b)
L2CAP Signaling Channel over BR/EDR
SDP
```

这些更偏经典蓝牙 BR/EDR 连接链路。对双模设备，如果应用目标是低功耗蓝牙配网，应优先确认是否启用了 BlueZ fallback、是否有外部 `bluetoothctl connect` 干扰、是否连接到了同名但非目标设备。

## 18. 常见问题

### 18.1 连接日志停在 ConnectToSelectedDevice 后很久才出现 direct ATT

通常原因是连接前又做了一次扫描或等待 BlueZ discovery 停止。当前实现会复用最近扫描结果；如果仍有等待，打开 `ORBBLE_TRACE=1` 查看是否出现扫描复用日志，以及 BlueZ 是否仍处于 `Discovering=true`。

### 18.2 direct ATT 失败，提示找不到 FFE0 或 FF03

说明 LE 链路可能已建立，但设备当前没有暴露固定配网服务。需要确认：

- 设备是否处于配网模式。
- 是否连接到了正确设备。
- 固件是否暴露 `0000ffe0-0000-1000-8000-00805f9b34fb`。
- 固件是否暴露 `0000ff03-0000-1000-8000-00805f9b34fb`。
- `FF03` 是否具备 read 和 write 能力。
- 设备固件升级导致 GATT handle 变化时，可尝试清除 handle 缓存（设置 `ORBBLE_LINUX_HANDLE_CACHE=0` 或删除 `~/.cache/orbble`）后重连对比。

### 18.3 `ListCharacteristics` 返回的 characteristic 数量与预期不一致

直连路径连接时只主动校验 `FFE0/FF03`，`ListCharacteristics` 刚连接后通常只返回 `FFE0/FF03`；此前流程中按需发现并缓存的 characteristic（如腕部蓝牙同步使用的 `FF06`、Wi-Fi 列表扫描使用的 `FF07`）也会出现在结果中，因此返回数量会随调用历史和 GATT handle 缓存（见第 16 节）变化，这是预期行为。排查时可用 `ORBBLE_LINUX_HANDLE_CACHE=0` 关闭缓存后重新连接对比。

如果需要完整 GATT 枚举，需要走 BlueZ GATT 路径，但双模设备上不保证 LE bearer。

### 18.4 Linux 直连路径上的 notification 接口

Linux direct LE ATT 路径会根据特征属性订阅 Notify 或 Indicate，并通过 CCCD 写入启用更新。`OrbBle_WaitForNotification()`、`OrbBle_WriteRequestAndWaitForNotification()`、`OrbBle_WriteCommandAndWaitForNotification()` 和 `OrbBle_ScanWifi()` 均支持该路径。Indication 到达时库自动回复 ATT Handle Value Confirmation。

配网和查询 IP 的同步协议仍推荐使用：

```text
OrbBle_ConfigureWifi()
OrbBle_RequestIp()
OrbBle_WriteRequestAndPollRead()
```

### 18.5 `bluetoothctl connect` 为什么有时看起来会走 LE

`bluetoothctl connect` 调用的是 BlueZ 连接策略，不提供稳定的“强制 LE bearer”参数。BlueZ 可能根据最近扫描结果、设备对象、地址类型、已知 UUID 或缓存状态选择 LE，因此有时会成功走 LE。但对双模设备这不是可依赖的产品行为，所以 OrbBle Linux 主路径不把 `bluetoothctl connect` 作为默认连接方式。

### 18.6 普通用户运行失败，sudo 运行成功

优先按目标系统策略处理蓝牙权限。常见处理包括：

- 将运行用户加入 `bluetooth` 组。
- 检查 `/etc/dbus-1/system.d/bluetooth.conf` 或发行版 BlueZ D-Bus policy。
- 检查 udev / rfkill / systemd service 状态。
- 对固定部署的可执行文件配置必要 capability。

不要在产品中长期依赖手工 `sudo` 运行 GUI 或业务进程。

### 18.7 双模设备上看到 BR/EDR HCI Create Connection

优先检查：

- 是否设置了 `ORBBLE_LINUX_ALLOW_BLUEZ_CONNECT_FALLBACK=1`。
- 是否有其他进程或脚本在执行 `bluetoothctl connect`。
- 是否使用了旧版本库或旧 demo。
- 是否 btmon 捕获的是另一台设备的连接。

推荐日志和 btmon 同时采集，用地址和时间戳对齐。

## 19. 最小 C API 示例

下面示例展示 Linux 配网的最小调用顺序。实际产品中建议补充错误转换、日志、线程调度和密码脱敏。

```c
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "OrbBle/orbble.h"

static void print_last_error(OrbBleHandle handle) {
    size_t required = 0;
    OrbBle_GetLastError(handle, NULL, 0, &required);
    /* required 为错误文本长度 + 1，正常情况下恒大于 0；保留判断作为防御。 */
    if (required == 0) {
        return;
    }

    char* text = (char*)malloc(required);
    if (text == NULL) {
        return;
    }

    if (OrbBle_GetLastError(handle, text, required, &required) == ORBBLE_STATUS_OK) {
        fprintf(stderr, "OrbBle error: %s\n", text);
    }
    free(text);
}

int main(void) {
    OrbBleHandle handle = NULL;
    OrbBleStatus status = OrbBle_Create(&handle);
    if (status != ORBBLE_STATUS_OK) {
        return 1;
    }

    size_t count = 0;
    status = OrbBle_ScanDevices(handle, 5000, NULL, &count);
    if (status != ORBBLE_STATUS_OK || count == 0) {
        print_last_error(handle);
        goto cleanup;
    }

    OrbBleDeviceInfo* devices =
        (OrbBleDeviceInfo*)malloc(sizeof(OrbBleDeviceInfo) * count);
    if (devices == NULL) {
        goto cleanup;
    }

    status = OrbBle_ScanDevices(handle, 5000, devices, &count);
    if (status != ORBBLE_STATUS_OK) {
        free(devices);
        print_last_error(handle);
        goto cleanup;
    }

    const char* address = devices[0].device_address;
    status = OrbBle_ConnectByAddress(handle, address, 5000);
    free(devices);
    if (status != ORBBLE_STATUS_OK) {
        print_last_error(handle);
        goto cleanup;
    }

    uint16_t mtu = 0;
    if (OrbBle_GetMtu(handle, &mtu) == ORBBLE_STATUS_OK) {
        printf("Connected. MTU payload = %u\n", mtu);
    }

    OrbBleWifiConfigResponse wifi = {0};
    status = OrbBle_ConfigureWifi(handle, "MyWiFi", "MyPassword", 15000, &wifi);
    if (status != ORBBLE_STATUS_OK || wifi.result != 0) {
        print_last_error(handle);
        goto cleanup;
    }

    for (int i = 0; i < 30; ++i) {
        OrbBleIpResponse ip = {0};
        status = OrbBle_RequestIp(handle, 1000, &ip);
        if (status == ORBBLE_STATUS_OK &&
            ip.result == ORBBLE_IP_RESULT_SUCCESS &&
            ip.ip[0] != '\0') {
            printf("Device IP: %s\n", ip.ip);
            break;
        }
        sleep(1);
    }

cleanup:
    OrbBle_Disconnect(handle);
    OrbBle_Destroy(handle);
    return 0;
}
```

## 20. 集成要点

- Linux 应用只依赖 `orbble.h` 和 `libOrbBle.so`。
- 构建 Linux 版需要 `libdbus-1-dev` 和 `libbluetooth-dev`。
- 双模设备配网应优先按地址连接，避免同名设备误连。
- 默认连接路径是 direct LE ATT socket，用于保证本程序走低功耗蓝牙。
- `bluetoothctl connect` 和 BlueZ `Device1.Connect()` 不能作为强制 LE 的保证。
- 默认 direct ATT 路径要求设备暴露固定 `FFE0/FF03`；如需 Wi-Fi 列表扫描，还需暴露具备 Notify 或 Indicate 属性和 CCCD 的 `FFE0/FF07`；如需腕部蓝牙同步，还需暴露 `FFE0/FF06`。
- Linux 直连路径支持 notification / indication；配网和 IP 查询仍使用写后轮询读。
- 多设备批量配网使用扫描快照和 `OrbBle_ProvisionWifiBatch()`（见第 14 节），调用阻塞且回调运行在批量工作线程上；Linux 上并发恒为 1，设备依次配网，统一轮询 IP。
- 直连路径会对请求的 characteristic 按需发现并缓存，GATT handle 缓存默认写入 `~/.cache/orbble`，可用 `ORBBLE_LINUX_HANDLE_CACHE=0` 关闭。
- 配对接口使用同步 Write Request 成功/失败语义，不依赖 notification。
- 日常联调用 `ORBBLE_DEBUG=1`，深度排查再用 `ORBBLE_TRACE=1`。
- 判断是否走 LE 时，以 OrbBle 日志和 `sudo btmon` 同时对齐确认。
- 单次配网结束后调用 `OrbBle_Disconnect()`。
- 应用退出时调用 `OrbBle_Destroy()`。

## 21. 示例

本节给出可直接编译运行的完整示例。单设备流程的最小调用顺序见第 19 节，这里重点演示多设备并行配网（扫描快照 + `OrbBle_ProvisionWifiBatch()`）。

### 21.1 多设备并行配网完整示例

```c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "OrbBle/orbble.h"

#define SCAN_TIMEOUT_MS 3000
#define MAX_SELECTED_DEVICES 8

static const char* BatchStateText(OrbBleBatchProvisionState state) {
    switch (state) {
        case ORBBLE_BATCH_PROVISION_QUEUED:        return "QUEUED";
        case ORBBLE_BATCH_PROVISION_CONNECTING:    return "CONNECTING";
        case ORBBLE_BATCH_PROVISION_PROVISIONING:  return "PROVISIONING";
        case ORBBLE_BATCH_PROVISION_REQUESTING_IP: return "REQUESTING_IP";
        case ORBBLE_BATCH_PROVISION_SUCCEEDED:     return "SUCCEEDED";
        case ORBBLE_BATCH_PROVISION_FAILED:        return "FAILED";
        default:                                      return "UNKNOWN";
    }
}

/* 进度回调可能在批量工作线程上触发：必须快速返回，不要在这里再次调用 OrbBle API。 */
static void OnBatchProgress(const OrbBleBatchProvisionResult* result, void* user_data) {
    (void)user_data;
    if (result == NULL) {
        return;
    }

    printf("[%zu] %-24s %-14s total=%llu ms",
           result->device_index,
           result->device.device_name[0] != '\0' ? result->device.device_name : "<unnamed>",
           BatchStateText(result->state),
           (unsigned long long)result->total_elapsed_ms);

    if (result->state == ORBBLE_BATCH_PROVISION_SUCCEEDED) {
        printf(" ip=%s", result->ip);
    } else if (result->state == ORBBLE_BATCH_PROVISION_FAILED) {
        printf(" status=%d reason=%s", (int)result->status, result->reason);
    }
    printf("\n");
    fflush(stdout);
}

int main(int argc, char** argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <ssid> <password> <device_index> [device_index ...]\n", argv[0]);
        return 1;
    }

    const char* ssid = argv[1];
    const char* password = argv[2];

    size_t selected[MAX_SELECTED_DEVICES];
    size_t selected_count = 0;
    for (int i = 3; i < argc && selected_count < MAX_SELECTED_DEVICES; ++i) {
        selected[selected_count++] = (size_t)strtoul(argv[i], NULL, 10);
    }

    /* 1. 一次扫描建立快照，后续连接直接复用快照中的原生外设对象，不再二次扫描。 */
    OrbBleScanSnapshot snapshot = NULL;
    OrbBleStatus status = OrbBle_CreateScanSnapshot(SCAN_TIMEOUT_MS, &snapshot);
    if (status != ORBBLE_STATUS_OK || snapshot == NULL) {
        fprintf(stderr, "OrbBle_CreateScanSnapshot failed: %d\n", (int)status);
        return 1;
    }

    /* 2. 按两阶段模式取回设备列表。 */
    size_t device_count = 0;
    status = OrbBle_GetScanSnapshotDevices(snapshot, NULL, &device_count);
    if (status != ORBBLE_STATUS_OK || device_count == 0) {
        fprintf(stderr, "no BLE device found: %d\n", (int)status);
        OrbBle_DestroyScanSnapshot(snapshot);
        return 1;
    }

    OrbBleDeviceInfo* devices =
        (OrbBleDeviceInfo*)malloc(sizeof(OrbBleDeviceInfo) * device_count);
    if (devices == NULL) {
        OrbBle_DestroyScanSnapshot(snapshot);
        return 1;
    }

    status = OrbBle_GetScanSnapshotDevices(snapshot, devices, &device_count);
    if (status != ORBBLE_STATUS_OK) {
        fprintf(stderr, "OrbBle_GetScanSnapshotDevices failed: %d\n", (int)status);
        free(devices);
        OrbBle_DestroyScanSnapshot(snapshot);
        return 1;
    }

    printf("Found %zu device(s):\n", device_count);
    for (size_t i = 0; i < device_count; ++i) {
        printf("  [%zu] %-24s %s rssi=%d connectable=%s\n",
               i,
               devices[i].device_name[0] != '\0' ? devices[i].device_name : "<unnamed>",
               devices[i].device_address,
               (int)devices[i].rssi,
               devices[i].is_connectable ? "yes" : "no");
    }

    /* 3. 校验索引：必须落在快照范围内、可连接且不重复，否则库会返回 INVALID_ARGUMENT。 */
    for (size_t i = 0; i < selected_count; ++i) {
        if (selected[i] >= device_count || !devices[selected[i]].is_connectable) {
            fprintf(stderr, "invalid or non-connectable device index: %zu\n", selected[i]);
            free(devices);
            OrbBle_DestroyScanSnapshot(snapshot);
            return 1;
        }
        for (size_t j = 0; j < i; ++j) {
            if (selected[j] == selected[i]) {
                fprintf(stderr, "duplicated device index: %zu\n", selected[i]);
                free(devices);
                OrbBle_DestroyScanSnapshot(snapshot);
                return 1;
            }
        }
    }
    free(devices);

    /* 4. 批量配网：阻塞直到所有选中设备到达终态。 */
    OrbBleBatchProvisionRequest request;
    memset(&request, 0, sizeof(request));
    request.device_indices = selected;
    request.device_count = selected_count;
    request.ssid = ssid;
    request.password = password;

    OrbBleBatchProvisionResult* results =
        (OrbBleBatchProvisionResult*)calloc(selected_count, sizeof(OrbBleBatchProvisionResult));
    if (results == NULL) {
        OrbBle_DestroyScanSnapshot(snapshot);
        return 1;
    }

    size_t result_count = selected_count;
    status = OrbBle_ProvisionWifiBatch(snapshot, &request, results, &result_count,
                                          OnBatchProgress, NULL);

    /* 5. 汇总逐设备权威结果：仅当全部设备成功时批量才返回 ORBBLE_STATUS_OK。 */
    size_t succeeded = 0;
    printf("\nBatch status=%d, results=%zu/%zu\n", (int)status, result_count, selected_count);
    for (size_t i = 0; i < result_count; ++i) {
        printf("  [%zu] %-24s %-14s status=%d",
               results[i].device_index,
               results[i].device.device_name[0] != '\0' ? results[i].device.device_name : "<unnamed>",
               BatchStateText(results[i].state),
               (int)results[i].status);
        if (results[i].ip[0] != '\0') {
            printf(" ip=%s", results[i].ip);
        }
        if (results[i].reason[0] != '\0') {
            printf(" reason=%s", results[i].reason);
        }
        printf("\n");

        if (results[i].state == ORBBLE_BATCH_PROVISION_SUCCEEDED) {
            ++succeeded;
        }
    }

    free(results);
    OrbBle_DestroyScanSnapshot(snapshot);
    return succeeded == selected_count ? 0 : 1;
}
```

要点说明：

- 批量配网不需要 `OrbBleHandle`：快照携带原生外设对象，库内部为每台设备建立独立会话，结束后自动断开并清理连接。
- `out_results` 容量必须 >= `device_count`，否则返回 `ORBBLE_STATUS_BUFFER_TOO_SMALL` 且不做任何配网；结果按 `device_indices` 顺序写入。
- 回调只是过程通知，权威结果以 `out_results` 为准；两者同时使用时，终态回调先于函数返回。
- Linux 上并发恒为 1：单工作线程先依次完成所有连接和 Wi-Fi 配置下发，全部 setup 任务结束后统一轮询 IP；轮询线程切换设备时，前后两次查询之间至少间隔 100 ms。因此设备较多时整批耗时明显长于 Windows / macOS。
- 该调用会阻塞，需要放在后台线程执行；`OrbBle_DestroyScanSnapshot()` 要在所有批量操作结束后再调用。

### 21.2 编译与运行

```bash
gcc -std=c11 -Wall -Wextra -I include MultiDeviceProvision.c \
    -L build/linux -lOrbBle -o MultiDeviceProvision

export LD_LIBRARY_PATH="$PWD/build/linux:${LD_LIBRARY_PATH:-}"
ORBBLE_DEBUG=1 ./MultiDeviceProvision "MyWiFi" "MyPassword" 0 1 2
```

程序参数为 SSID、密码以及要配网的设备索引（对应扫描输出中的方括号编号），最多支持 8 台设备同时提交。批量配网的关键日志（连接、A001 下发、A002 轮询、超时原因）会随 `ORBBLE_DEBUG=1` 一起输出，排查方法见 `docs/troubleshooting/MultiDeviceWifiConfig_Diagnostics.md`。
