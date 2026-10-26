# OrbBle macOS 开发指引

本文面向在 macOS 应用或命令行工具中使用 `OrbBle` 的开发者，介绍库集成、BLE 操作、CoreBluetooth 权限、线程模型以及 Wi-Fi 列表扫描、Wi-Fi 配网、IP 查询和腕部蓝牙名称同步的调用方式。

macOS 版使用 OrbBle 的 CoreBluetooth backend，对外提供跨平台 C ABI。`OrbBleObjC.h` 是 C API 之上的 Objective-C / Objective-C++ 薄封装，不修改公共 C API。

## 1. macOS 版能力概览

macOS 版提供以下能力：

- 扫描附近 BLE 设备，获取名称、地址、RSSI 和可连接状态。
- 按设备名称或地址连接 BLE 外设。
- 查询连接状态和协商后的 MTU。
- 枚举 characteristic，读取或写入 characteristic 数据。
- 使用 Write Request、Write Command，以及写入后等待通知或轮询读取。
- 使用固定 `FFE0/FF03` Write 和 `FFE0/FF07` Notify 通道完成 Wi-Fi 列表扫描。
- 使用固定 `FFE0/FF03` 协议通道完成 Wi-Fi 配网和 IP 查询。
- 多设备并行配网（扫描快照 + 批量下发 Wi-Fi 配置并轮询 IP）。
- 使用固定 `FFE0/FF06` 通道同步腕部蓝牙名称列表。

注意：

- macOS 版使用原生动态库 `libOrbBle.dylib`，不要按 iOS XCFramework 的方式接入。
- BLE 扫描、连接和 GATT 读写必须在带蓝牙硬件的 macOS 设备上验证。
- macOS 系统蓝牙设置、TCC 蓝牙授权和外设配对提示由系统管理。

## 2. 集成前准备

应用接入前需要准备：

- macOS 应用或命令行工具工程。
- macOS 版本的 `libOrbBle.dylib`。
- 公共头文件 `include/OrbBle/orbble.h`。
- 使用 Objective-C 封装时的 `include/OrbBle/OrbBleObjC.h`。
- `CoreBluetooth.framework`；Objective-C / Objective-C++ 工程还需要 `Foundation.framework`。
- 应用 `Info.plist` 中的蓝牙用途说明。

也可以直接使用仓库 `release/` 目录下的预编译发布包（如 `OrbBle-macos-arm64-2.0.3/`，含 `lib/`、`include/`、`examples/`、`docs/`）。

权限声明示例：

```xml
<key>NSBluetoothAlwaysUsageDescription</key>
<string>App 需要通过蓝牙连接附近的 BLE 设备。</string>
```

使用 Objective-C 封装时，源文件必须是 `.m` 或 `.mm`，不能是纯 C / 纯 C++ 文件。

## 3. 工程集成

### 3.1 CMake 工程

将头文件目录和动态库目录加入应用 target，并链接系统框架：

```cmake
add_executable(MyMacApp main.cpp)

target_include_directories(MyMacApp PRIVATE
    /path/to/OrbBle/include)
target_link_directories(MyMacApp PRIVATE
    /path/to/OrbBle/lib)
target_link_libraries(MyMacApp PRIVATE
    OrbBle
    "-framework CoreBluetooth"
    "-framework Foundation")
```

开发阶段可以将动态库目录加入运行时搜索路径：

```cmake
set_target_properties(MyMacApp PROPERTIES
    BUILD_RPATH "/path/to/OrbBle/lib")
```

发布应用时，建议将 `libOrbBle.dylib` 放入 App bundle 的 `Contents/Frameworks`，并使用 `@rpath` 或 `@loader_path` 配置相对路径，不要依赖开发机上的绝对路径。

### 3.2 Xcode 工程

1. 将 `include` 加入 Header Search Paths。
2. 在 `Link Binary With Libraries` 中加入 `libOrbBle.dylib`。
3. 加入 `CoreBluetooth.framework` 和 `Foundation.framework`。
4. 在 Runpath Search Paths 中配置动态库所在的相对目录，例如 `@loader_path/../Frameworks`。
5. 在 `Info.plist` 中加入 `NSBluetoothAlwaysUsageDescription`。
6. 如果分发到其他 Mac，确认应用和动态库包含相同的目标架构，并分别完成代码签名。

应用启动后找不到动态库时，可以检查依赖路径：

```bash
otool -L MyMacApp.app/Contents/MacOS/MyMacApp
otool -L MyMacApp.app/Contents/Frameworks/libOrbBle.dylib
```

## 4. C API 接入

### 4.1 引入头文件和管理 session

```cpp
#include <OrbBle/orbble.h>
```

每个 BLE 业务流程建议使用一个独立的 `OrbBleHandle`：

```cpp
OrbBleHandle handle = nullptr;
OrbBleStatus status = OrbBle_Create(&handle);
if (status != ORBBLE_STATUS_OK) {
    return;
}

// 在后台串行队列执行扫描、连接和 GATT 操作。

OrbBle_Disconnect(handle);
OrbBle_Destroy(handle);
```

同一个 handle 不要并发执行多个 BLE 操作。应用退出或业务模块释放时，如果仍处于连接状态，应先调用 `OrbBle_Disconnect()`，再调用 `OrbBle_Destroy()`。

### 4.2 扫描 BLE 设备

普通扫描使用两次调用方式：第一次查询数量，第二次获取结果。

```cpp
size_t count = 0;
OrbBleStatus status =
    OrbBle_ScanDevices(handle, 5000, nullptr, &count);

if (status == ORBBLE_STATUS_OK && count > 0) {
    std::vector<OrbBleDeviceInfo> devices(count);
    size_t capacity = devices.size();
    status = OrbBle_ScanDevices(
        handle, 5000, devices.data(), &capacity);

    if (status == ORBBLE_STATUS_OK) {
        for (size_t index = 0; index < capacity; ++index) {
            // device_name、device_address、rssi、is_connectable
        }
    }
}
```

使用规则：

- `scan_timeout_ms <= 0` 使用库默认扫描超时。
- 第一次传入 `items == NULL` 查询设备数量，第二次传入输出数组。
- 数组空间不足时返回 `ORBBLE_STATUS_BUFFER_TOO_SMALL`。
- 该接口只扫描 BLE 设备，不包含经典蓝牙设备。
- 扫描后紧接着连接时，库会在短时间窗口内优先复用最近的扫描结果。

如果需要边扫描边显示结果，可使用 `OrbBle_ScanDevicesRealtime()`。回调可能运行在底层工作线程中，必须快速返回；不要在回调中对同一个 handle 调用扫描、连接、读写、断开或错误获取 API。需要更新 UI 时，先复制数据，再切回主线程。

### 4.3 连接、诊断和 GATT 操作

扫描后建议优先使用设备地址连接：

```cpp
status = OrbBle_ConnectByAddress(
    handle, device.device_address, 5000);
if (status != ORBBLE_STATUS_OK) {
    // 使用 OrbBle_GetLastError() 获取详细错误。
}

uint16_t mtu = 0;
status = OrbBle_GetMtu(handle, &mtu);
```

连接成功后可以枚举 characteristic：

```cpp
size_t characteristic_count = 0;
status = OrbBle_ListCharacteristics(
    handle, nullptr, &characteristic_count);

std::vector<OrbBleCharacteristicInfo> characteristics(
    characteristic_count);
if (characteristic_count > 0) {
    status = OrbBle_ListCharacteristics(
        handle, characteristics.data(), &characteristic_count);
}
```

通用读写接口：

```cpp
OrbBle_Read(
    handle, service_uuid, characteristic_uuid, &data, &data_size);
OrbBle_WriteRequest(
    handle, service_uuid, characteristic_uuid, bytes, byte_count);
OrbBle_WriteCommand(
    handle, service_uuid, characteristic_uuid, bytes, byte_count);
```

`OrbBle_Read()` 及其他返回动态内存的接口成功后，必须使用库提供的释放函数：

```cpp
OrbBle_FreeMemory(data);
```

不要使用 `free()` 或 `delete` 释放库分配的缓冲区。写入后等待通知或轮询读取接口返回的缓冲区也必须使用 `OrbBle_FreeMemory()` 释放。

## 5. Objective-C / Objective-C++ 接入

### 5.1 创建客户端和扫描

```objc
#import <OrbBle/OrbBleObjC.h>

OrbBleStatus status = ORBBLE_STATUS_OK;
ORBBLEClient *client =
    [[ORBBLEClient alloc] initWithStatus:&status];
if (client == nil || status != ORBBLE_STATUS_OK) {
    return;
}

NSArray<ORBBLEDeviceInfo *> *devices = nil;
status = [client scanDevicesWithTimeoutMs:5000 devices:&devices];
```

### 5.2 连接和枚举 characteristic

```objc
ORBBLEDeviceInfo *device = devices.firstObject;
status = [client connectByAddress:device.deviceAddress
                    scanTimeoutMs:5000];

NSArray<ORBBLECharacteristicInfo *> *characteristics = nil;
status = [client listCharacteristics:&characteristics];
```

也可以调用 `connectByName:scanTimeoutMs:` 按设备名称连接。若扫描结果中有稳定地址，建议优先按地址连接。

### 5.3 固定协议接口

```objc
ORBBLEWifiProvisioningResult *wifiResult = nil;
status = [client configureWiFiWithSSID:@"MyWiFi"
                              password:@"MyPassword"
                             timeoutMs:15000
                     provisioningResult:&wifiResult];

NSArray<ORBBLEWifiScanResult *> *wifiScanResults = nil;
uint8_t deviceStatusCode = 0;
status = [client scanWiFiWithSSIDPrefix:@"Office"
                        scanTimeSeconds:2
                           fragmentSize:64
                              timeoutMs:0
                       deviceStatusCode:&deviceStatusCode
                                results:&wifiScanResults];

ORBBLEIPAddressResult *ipResult = nil;
status = [client requestIPAddressWithTimeoutMs:1000
                                        result:&ipResult];

status = [client syncWristBluetoothNames:
                    @[@"Orb-Wrist-A", @"Orb-Wrist-B"]];
```

`status` 表示 BLE 传输和协议解析是否成功；配网结果还要检查 `wifiResult.resultCode` 或 `wifiResult.successful`，IP 结果还要检查 `ipResult.resultCode` 和 `ipResult.ipAddress`。

耗时操作应放到后台串行队列，完成后回到主线程更新 AppKit UI。仓库中的 `examples/macos-app/OrbBleMacOSDemo.mm` 可作为 AppKit 调用参考。

## 6. Wi-Fi 配网和 IP 查询流程

推荐调用顺序：

```text
创建 OrbBleHandle 或 ORBBLEClient
  -> 扫描 BLE 设备
  -> 用户选择目标设备
  -> 优先按地址连接
  -> 查询连接状态、MTU 和 characteristic
  -> 如需同步腕部蓝牙名称，调用同步接口
  -> 调用 Wi-Fi 配网接口
  -> 循环查询设备 IP
  -> 获取 IP 后断开 BLE 连接
  -> 释放 session 或 client
```

常用超时建议：

```text
BLE scan timeout:             3000-5000 ms
BLE connect timeout:          5000 ms
Wi-Fi provisioning timeout:   15000 ms
IP single request timeout:    1000 ms
IP total wait timeout:        30000 ms
IP poll interval:             1000 ms
```

`OrbBle_ConfigureWifi()` 返回 `ORBBLE_STATUS_OK` 只表示 BLE 写入和配网响应解析成功，还需要检查 `OrbBleWifiConfigResponse.result`。设备接受配置后可能仍在连接路由器，应继续调用 `OrbBle_RequestIp()`：

- `ORBBLE_IP_RESULT_SUCCESS`：读取 `response.ip`。
- `ORBBLE_IP_RESULT_CONFIGURING`：等待后重试。
- `ORBBLE_IP_RESULT_NOT_CONFIGURED`：设备尚未完成配置。
- `ORBBLE_IP_RESULT_CONFIGURE_FAILED`：读取 `response.reason` 并处理失败。

## 7. 多设备批量配网

`ORBBLEClient` 提供基于扫描快照的多设备批量配网：库内部先执行一次扫描建立快照，再按地址并发连接设备、下发 Wi-Fi 配置并轮询设备 IP。

```objc
[client provisionWiFiBatchWithSSID:@"MyWiFi"
                          password:@"MyPassword"
                   deviceAddresses:@[@"AA:BB:CC:DD:EE:F0", @"AA:BB:CC:DD:EE:F1"]
                     scanTimeoutMs:3000
                   progressHandler:^(ORBBLEBatchProvisioningResult *result) {
                       // result.state / result.status / result.deviceName ...
                   }
                        completion:^(OrbBleStatus status,
                                     NSArray<ORBBLEBatchProvisioningResult *> *results) {
                            // 批量结束，逐项检查 results
                        }];
```

行为说明：

- `progressHandler` 和 `completion` 都在主队列回调，BLE 工作在调用方线程之外执行；因此可以安全地在回调中更新 AppKit UI，但回调本身应快速返回。
- `deviceAddresses` 不能重复，且必须能匹配新扫描快照中的可连接设备；地址无效或重复时整批失败，`completion` 返回 `ORBBLE_STATUS_DEVICE_NOT_FOUND` 或 `ORBBLE_STATUS_INVALID_ARGUMENT` 和空结果数组。
- `status == ORBBLE_STATUS_OK` 表示所有选中设备都成功；部分设备失败时逐项检查 `results`。
- 并发数固定为 `min(设备数, 5)`，超出的设备自动排队；连接失败按库内常量重试 3 次。
- `ORBBLEBatchProvisioningResult` 携带 `deviceIndex`、`deviceName`、`deviceAddress`、`state`、`status`、`wifiResult`、`reason`、各阶段耗时，以及 `ipResult` 和 `ipAddress`。
- `ORBBLEBatchProvisioningState` 取值：`Queued` / `Connecting` / `Provisioning` / `Succeeded` / `Failed` / `RequestingIPAddress`。
- 该方法不占用 `client` 当前连接；已配网设备在结束后由库自动断开并清理。

## 8. 固定协议说明

当前便捷接口使用以下固定 GATT 通道：

```text
service UUID:          0000ffe0-0000-1000-8000-00805f9b34fb
配网 / IP 查询通道:     0000ff03-0000-1000-8000-00805f9b34fb
Wi-Fi 列表扫描通道:     0000ff03 写 + 0000ff07 Notify
腕部蓝牙同步通道:       0000ff06
```

C API：

```c
OrbBle_ConfigureWifi(handle, ssid, password, timeout_ms, &response);
OrbBle_RequestIp(handle, timeout_ms, &response);
OrbBle_ScanWifi(handle, ssid_prefix, scan_time_seconds, fragment_size,
                   timeout_ms, &results, &result_count, &device_status_code);
OrbBle_SyncWristBluetoothNames(handle, device_names, device_count);
```

接口约束：

- Wi-Fi 列表扫描时间为 `1..60` 秒，分片大小为 `8..509` 字节，SSID 前缀不超过 16 个 UTF-8 字节；`timeout_ms <= 0` 时等待首片的时间为 `scan_time_seconds + 10` 秒，后续分片间隔超时为 1000 ms。
- 腕部蓝牙同步的名称数量为 `1..8`。
- 单个名称为 `1..32` 个 UTF-8/ASCII 字节。
- 腕部蓝牙同步所需 ATT MTU 按请求实际负载动态校验（负载 + 3 字节），已知 MTU 不足时库会在本地拒绝请求；8 个 32 字节名称的最大帧对应 MTU 为 275。
- 腕部蓝牙同步使用 `FF06` Write Request；返回 `ORBBLE_STATUS_OK` 表示设备接受了写请求。
- 如果设备使用其他协议通道，可先调用 `OrbBle_ProtocolConfigureChannel()`，再使用通用协议接口；固定 helper 不需要应用层自行拼接命令帧。各命令帧的完整字节布局见 `docs/protocol/BLE设备通信协议设计文档.md`。

## 9. 权限、线程和生命周期

### 9.1 蓝牙权限

- `Info.plist` 必须包含 `NSBluetoothAlwaysUsageDescription`。
- 第一次访问 CoreBluetooth 时，系统会请求当前进程或 App 的蓝牙权限。
- 系统蓝牙开关打开不等于当前 App 已获准访问；需要在“系统设置 -> 隐私与安全性 -> 蓝牙”中确认权限。
- 更换 bundle identifier、签名身份或启动位置后，TCC 可能将应用视为新的客户端，需要重新授权。
- 首次验证建议启动带有稳定 App bundle 的图形应用；排查权限问题时不要只运行未签名的临时二进制。

### 9.2 线程模型

- 不要在 AppKit 主线程执行长时间扫描、连接、配网或 IP 轮询。
- 为同一个 handle / client 使用串行后台队列，避免并发 BLE 操作。
- 实时扫描回调可能来自底层工作线程，不要在回调中直接操作 UI。
- 所有耗时操作完成后，再回到主线程刷新窗口、表格和状态标签。

### 9.3 资源释放

- 配网完成或失败后建议调用 `OrbBle_Disconnect()` 或 `-[ORBBLEClient disconnect]`。
- C API 创建的 handle 必须调用 `OrbBle_Destroy()`。
- C API 返回的动态内存必须调用 `OrbBle_FreeMemory()`。
- ObjC 客户端由 ARC 或 ObjC 生命周期管理，但仍需显式断开 BLE 连接。

## 10. 示例程序

如果使用仓库提供的 macOS 图形示例，可启动 `OrbBleMacOSDemo.app` 验证：

- 扫描并查看设备名称、地址、RSSI 和可连接状态。
- 选择设备并按地址连接。
- 查看连接状态、MTU 和 characteristic 能力。
- 执行 Wi-Fi 配网并查询设备 IP。
- 扫描设备侧 Wi-Fi 列表并填充 SSID 选择框。
- 选择最多 8 个设备名称并同步腕部蓝牙配对列表。

命令行示例 `OrbBleDemo` 和 `OrbBleScanDemo` 可用于验证 C API。首次授权或排查 TCC 问题时，优先使用图形 App，并在系统设置中确认对应应用的蓝牙权限。

## 11. 常见问题

### 11.1 应用启动后找不到动态库

检查：

- `otool -L` 是否显示正确的 `@rpath` 或 `@loader_path`。
- App 的 Runpath Search Paths 是否包含动态库目录。
- `libOrbBle.dylib` 是否位于应用预期的 `Contents/Frameworks` 目录。
- 应用和动态库是否都包含当前 Mac 的目标架构。
- 是否误用了开发机上的绝对路径。

### 11.2 系统蓝牙已打开但状态为未授权

检查：

- `Info.plist` 是否包含 `NSBluetoothAlwaysUsageDescription`。
- 是否从正确的 App bundle 或已签名命令行工具启动。
- “系统设置 -> 隐私与安全性 -> 蓝牙”是否允许当前应用。
- 应用是否更换过 bundle identifier 或签名身份。
- 通过 `OrbBle_GetLastError()` 或 `lastErrorMessage` 查看详细诊断信息（可按 "Wi-Fi"、"腕部" 等关键词检索）。

### 11.3 扫描不到 BLE 设备

确认：

- Mac 蓝牙开关已打开，设备处于广播状态。
- 设备是 BLE 外设，而不是仅支持经典蓝牙。
- 已等待完整扫描窗口，建议使用 `3000-5000 ms`。
- 目标设备没有被其他主机独占连接。
- 设备最近改过名时，确认使用的是新名称；扫描结果以设备当前广播名称为准。
- 使用图形 App 和命令行 Demo 交叉验证。

### 11.4 连接失败或 characteristic 为空

确认：

- 设备的 `is_connectable` 为非零。
- 优先使用扫描结果中的地址连接，必要时重新扫描。
- 连接成功后再调用 `OrbBle_ListCharacteristics()`。
- 检查设备是否已经断开，或是否需要确认系统配对提示。
- 通过 `OrbBle_GetLastError()` 获取详细错误。

### 11.5 配网成功但没有 IP

配网成功只表示设备接受 Wi-Fi 配置，不代表 DHCP 已完成。继续调用 `OrbBle_RequestIp()`，并排查：

- SSID 和密码是否正确。
- 设备是否支持目标 Wi-Fi 频段。
- 路由器 DHCP 是否分配 IP。
- 设备是否仍处于 `ORBBLE_IP_RESULT_CONFIGURING` 状态。
- BLE 连接是否在轮询期间保持有效。

### 11.6 腕部蓝牙同步失败

检查：

- 名称数量是否在 `1..8` 范围内。
- 每个名称是否为 `1..32` 个 UTF-8/ASCII 字节。
- 连接后的 MTU 是否至少为 `275`。
- 目标设备是否暴露固定 `FFE0/FF06` 通道。
- 是否使用了 Write Request，并在失败时读取详细错误文本。

## 12. 集成要点

- macOS 使用 `libOrbBle.dylib`，不要按 iOS XCFramework 方式集成。
- C++、Qt 等工程可以直接调用 `orbble.h` 中的 C API。
- Objective-C / Objective-C++ 工程可以使用 `ORBBLEClient` 薄封装。
- 应用必须链接 `CoreBluetooth.framework`，并声明 `NSBluetoothAlwaysUsageDescription`。
- 扫描、连接、读写、配网和 IP 轮询放在后台串行队列，UI 更新回到主线程。
- C API 分配的缓冲区只使用 `OrbBle_FreeMemory()` 释放。
- 配网和 IP 查询使用固定 `FFE0/FF03` helper；配对接口使用固定 `FFE0/FF06` 写请求。
- 多设备并行配网使用 `provisionWiFiBatchWithSSID:...`（见第 7 节），回调在主队列，适合直接更新 UI。
- BLE 功能必须以实际 macOS 设备测试结果为准。

## 13. 示例

本节给出可直接编译运行的完整示例，重点演示多设备并行配网。C API 版本适合 C / C++ / Qt 工程，`ORBBLEClient` 版本适合 Objective-C / Objective-C++ 工程。

### 13.1 C API 并行配网完整示例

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

/* 进度回调可能在批量工作线程上并发触发：必须快速返回，不要在这里操作 UI。 */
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

编译和运行：

```bash
clang -std=c11 -Wall -I /path/to/OrbBle/include MultiDeviceProvision.c \
    -L /path/to/OrbBle/lib -lOrbBle \
    -framework CoreBluetooth -framework Foundation \
    -Wl,-rpath,/path/to/OrbBle/lib \
    -o MultiDeviceProvision

./MultiDeviceProvision "MyWiFi" "MyPassword" 0 1 2
```

要点说明：

- 批量配网不需要 `OrbBleHandle`：快照携带原生外设对象，库内部为每台设备建立独立会话，结束后自动断开并清理连接。
- `out_results` 容量必须 >= `device_count`，否则返回 `ORBBLE_STATUS_BUFFER_TOO_SMALL` 且不做任何配网；结果按 `device_indices` 顺序写入。
- 并发数固定为 `min(设备数, 5)`；设备数不超过并发数时，每台设备独立完成连接、配置下发和 IP 轮询，互不等待。
- 命令行工具首次访问 CoreBluetooth 时同样会触发蓝牙权限请求；排查授权问题时优先使用带稳定 bundle 的图形 App（见第 9.1 节）。

### 13.2 ORBBLEClient 并行配网示例

```objc
#import <OrbBle/OrbBleObjC.h>

static NSString *ORBBLEBatchStateName(ORBBLEBatchProvisioningState state) {
    switch (state) {
        case ORBBLEBatchProvisioningStateQueued:              return @"QUEUED";
        case ORBBLEBatchProvisioningStateConnecting:          return @"CONNECTING";
        case ORBBLEBatchProvisioningStateProvisioning:        return @"PROVISIONING";
        case ORBBLEBatchProvisioningStateRequestingIPAddress: return @"REQUESTING_IP";
        case ORBBLEBatchProvisioningStateSucceeded:           return @"SUCCEEDED";
        case ORBBLEBatchProvisioningStateFailed:              return @"FAILED";
    }
    return @"UNKNOWN";
}

- (void)provisionDevices:(NSArray<NSString *> *)addresses
                    ssid:(NSString *)ssid
                password:(NSString *)password {
    OrbBleStatus clientStatus = ORBBLE_STATUS_OK;
    ORBBLEClient *client = [[ORBBLEClient alloc] initWithStatus:&clientStatus];
    if (client == nil || clientStatus != ORBBLE_STATUS_OK) {
        NSLog(@"ORBBLEClient init failed: %d", (int)clientStatus);
        return;
    }

    [client provisionWiFiBatchWithSSID:ssid
                              password:password
                       deviceAddresses:addresses
                         scanTimeoutMs:3000
                       progressHandler:^(ORBBLEBatchProvisioningResult *result) {
                           // 主队列回调，可以直接刷新 AppKit UI。
                           NSLog(@"[%lu] %@ %@", (unsigned long)result.deviceIndex,
                                 result.deviceName, ORBBLEBatchStateName(result.state));
                       }
                            completion:^(OrbBleStatus status,
                                         NSArray<ORBBLEBatchProvisioningResult *> *results) {
                                NSUInteger succeeded = 0;
                                for (ORBBLEBatchProvisioningResult *result in results) {
                                    if (result.state == ORBBLEBatchProvisioningStateSucceeded) {
                                        ++succeeded;
                                        NSLog(@"%@ -> %@", result.deviceName, result.ipAddress);
                                    } else {
                                        NSLog(@"%@ failed: status=%d reason=%@",
                                              result.deviceName, (int)result.status, result.reason);
                                    }
                                }
                                NSLog(@"batch status=%d, %lu/%lu succeeded", (int)status,
                                      (unsigned long)succeeded, (unsigned long)results.count);
                            }];
}
```

行为说明：

- 传入的地址必须来自本机最近一次扫描结果，且必须能匹配批量内部新建快照中的可连接设备；地址重复或无法匹配时整批失败，`completion` 返回 `ORBBLE_STATUS_INVALID_ARGUMENT` 或 `ORBBLE_STATUS_DEVICE_NOT_FOUND`。
- `progressHandler` 和 `completion` 都在主队列回调，可以直接更新 UI，但回调本身应快速返回。
- 批量过程不占用 `client` 当前的连接；配网完成的设备由库自动断开并清理。
