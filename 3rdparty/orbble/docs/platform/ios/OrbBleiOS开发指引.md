# OrbBle iOS 开发指引

本文面向需要在 iOS App 中接入 `OrbBle` 的开发者，说明 iOS 版如何集成 XCFramework、调用 C API 或 Objective-C 封装、执行 BLE 扫描、连接、Wi-Fi 列表扫描、Wi-Fi 配网、IP 查询和腕部蓝牙同步。

当前项目以 `include/OrbBle/orbble.h` 作为唯一公共 C ABI。iOS 专用 Objective-C 封装只是在该 C API 之上的薄包装，不修改也不扩展公共 C 头文件。

## 1. iOS 版能力概览

iOS 版主要提供以下能力：

- 扫描附近 BLE 设备。
- 实时扫描（回调式，设备出现或更新时即时回调）。
- 获取设备名称、地址、RSSI 和是否可连接。
- 按设备名称或地址连接 BLE 外设。
- 查询连接状态和 MTU。
- 枚举 characteristic。
- 读取和写入 characteristic。
- 使用固定 `FFE0/FF03` 协议 helper 完成 Wi-Fi 配网。
- 通过 BLE 查询设备 IP。
- 扫描设备侧 Wi-Fi 列表（固定 `FF03` 写 + `FF07` Notify 通道）。
- 多设备并行配网（扫描快照 + 批量下发 Wi-Fi 配置并轮询 IP）。
- 使用固定 `FFE0/FF06` 通道同步腕部蓝牙名称列表。
- 通过 Swift 示例验证 XCFramework 集成。
- 通过 Objective-C 封装简化 Objective-C / Objective-C++ 工程接入。

说明：

- iOS 底层 BLE 能力由 OrbBle 的 CoreBluetooth backend 提供。
- 扫描默认过滤掉无名称的广播设备；如需查看全部设备，可在 Xcode Scheme 的 Environment Variables 中设置 `ORBBLE_ALLOW_UNNAMED_SCAN_RESULTS=1`。
- 设备改名后会即时反映在扫描与实时扫描结果中（以最新广播名称为准）。
- iOS 真机才能验证 BLE 扫描、连接和 GATT 读写。
- 模拟器主要用于验证工程集成、链接和界面逻辑。

## 2. 发布包内容

iOS 发布包核心内容：

```text
xcframework/OrbBle.xcframework
include/OrbBle/orbble.h
include/OrbBle/OrbBleObjC.h
include/module.modulemap
docs/OrbBleiOS开发指引.md
docs/USER_GUIDE.md
examples/ios-swift/
```

其中：

- `orbble.h`：跨平台 C API，和 Windows、Linux、Android 共用。
- `OrbBleObjC.h`：iOS 专用 Objective-C 封装。
- `module.modulemap`：供 Xcode / Swift 导入 C API 和 ObjC 封装。
- `OrbBle.xcframework`：合并后的 iOS 静态库，包含 OrbBle 和所需 OrbBle 静态库。
- `examples/ios-swift/`：可直接打开和构建的 Swift 示例工程。

## 3. 环境要求

建议环境：

- macOS。
- Xcode。
- CMake 3.20+。
- iOS 15.0 或更高版本。
- iPhone 或 iPad 真机用于 BLE 验证。

构建 iOS 库必须在 macOS 上执行：

```bash
./scripts/build_ios.sh Release 15.0
```

生成发布包：

```bash
./scripts/package_release_ios.sh 2.0.3 build/ios-iphoneos build/ios-iphonesimulator Release release
```

生成发布包和 ZIP：

```bash
./scripts/make_release_ios.sh 2.0.3 build/ios-iphoneos build/ios-iphonesimulator Release release
```

两个脚本的版本参数均可省略，省略时自动读取仓库根目录 `VERSION` 文件。

## 4. Xcode 集成

集成步骤：

1. 将 `xcframework/OrbBle.xcframework` 拖入 Xcode 工程。
2. 在目标 Target 的 `Frameworks, Libraries, and Embedded Content` 中确认已链接。
3. 链接系统框架：
   - `Foundation.framework`
   - `CoreBluetooth.framework`
4. 在 `Info.plist` 中增加蓝牙权限说明：
   - `NSBluetoothAlwaysUsageDescription`

权限示例：

```xml
<key>NSBluetoothAlwaysUsageDescription</key>
<string>App 需要通过蓝牙连接附近设备。</string>
```

如果使用 Swift 直接调用 C API，需要在 bridging header 中包含：

```objc
#include <OrbBle/orbble.h>
```

如果使用 Objective-C 封装，需要导入：

```objc
#import <OrbBle/OrbBleObjC.h>
```

## 5. Swift 接入

Swift 示例工程位于：

```text
examples/ios-swift/OrbBleiOSDemo.xcodeproj
```

源码树中验证发布包：

```bash
./examples/ios-swift/stage_xcframework.sh /absolute/path/to/OrbBle.xcframework
./examples/ios-swift/build_demo.sh
```

Swift 示例通过 bridging header 直接调用 C API：

```swift
var handle: OrbBleHandle = nil
let status = OrbBle_Create(&handle)
```

固定协议配网：

```swift
var response = OrbBleWifiConfigResponse()
let status = ssid.withCString { ssidPtr in
    password.withCString { passwordPtr in
        OrbBle_ConfigureWifi(handle, ssidPtr, passwordPtr, 15_000, &response)
    }
}
```

固定协议查询 IP：

```swift
var response = OrbBleIpResponse()
let status = OrbBle_RequestIp(handle, 1000, &response)
```

Wi-Fi 列表扫描：

```swift
var results: UnsafeMutablePointer<OrbBleWifiScanResult>?
var resultCount = 0
var deviceStatusCode: UInt8 = 0
let scanStatus = "Office".withCString { prefix in
    OrbBle_ScanWifi(handle, prefix, 2, 64, 0, &results, &resultCount, &deviceStatusCode)
}
defer {
    if let nativeResults = results {
        OrbBle_FreeMemory(UnsafeMutableRawPointer(nativeResults))
    }
}
```

`scanStatus == ORBBLE_STATUS_OK` 时，`results` 的前 `resultCount` 项为设备返回的 SSID 列表（顺序由设备端按 RSSI 降序约定返回，库原样透传，不做排序）；设备端非零状态码返回 `ORBBLE_STATUS_REMOTE_ERROR`，同时写入 `deviceStatusCode`。iOS Swift 示例工程本身未演示 Wi-Fi 列表扫描，需要时可直接按上述方式在工程中调用。

腕部蓝牙同步可直接调用 C API，Swift 示例工程中已经封装了 `syncWristBluetoothNames(handle:names:)`：

```swift
let status = syncWristBluetoothNames(
    handle: handle,
    names: ["Orb-Wrist-A", "Orb-Wrist-B"]
)
```

## 6. Objective-C 接入

Objective-C 工程可以使用 `ORBBLEClient`：

```objc
OrbBleStatus status = ORBBLE_STATUS_OK;
ORBBLEClient *client = [[ORBBLEClient alloc] initWithStatus:&status];
if (client == nil || status != ORBBLE_STATUS_OK) {
    return;
}
```

扫描设备：

```objc
NSArray<ORBBLEDeviceInfo *> *devices = nil;
OrbBleStatus status = [client scanDevicesWithTimeoutMs:5000 devices:&devices];
```

实时扫描设备：

```objc
NSArray<ORBBLEDeviceInfo *> *devices = nil;
OrbBleStatus status =
    [client scanDevicesRealtimeWithTimeoutMs:5000
                               resultHandler:^(ORBBLEDeviceInfo *device,
                                               ORBBLEScanEventType eventType) {
                                   NSLog(@"scan event=%ld device=%@", (long)eventType, device.deviceName);
                               }
                                     devices:&devices];
```

注意：

- 实时扫描回调仍然可能在底层扫描线程触发，因此不要在回调里再次操作同一个 `client`。
- 回调中不要继续调用扫描、连接、读写、断开或错误读取接口；如需后续 BLE 操作，请在实时扫描方法返回后再执行。

按地址连接：

```objc
OrbBleStatus status = [client connectByAddress:@"01:23:45:67:89:A0" scanTimeoutMs:5000];
```

配网：

```objc
ORBBLEWifiProvisioningResult *result = nil;
OrbBleStatus status = [client configureWiFiWithSSID:@"MyWiFi"
                                              password:@"MyPassword"
                                             timeoutMs:15000
                                    provisioningResult:&result];
```

Wi-Fi 列表扫描：

```objc
NSArray<ORBBLEWifiScanResult *> *wifiResults = nil;
uint8_t deviceStatusCode = 0;
OrbBleStatus status = [client scanWiFiWithSSIDPrefix:@"Office"
                                        scanTimeSeconds:2
                                           fragmentSize:64
                                              timeoutMs:0
                                       deviceStatusCode:&deviceStatusCode
                                                results:&wifiResults];
```

查询 IP：

```objc
ORBBLEIPAddressResult *ipResult = nil;
OrbBleStatus status = [client requestIPAddressWithTimeoutMs:1000 result:&ipResult];
```

腕部蓝牙同步：

```objc
OrbBleStatus status =
    [client syncWristBluetoothNames:@[@"Orb-Wrist-A", @"Orb-Wrist-B"]];
```

旧 iOS 示例中带 `serviceUUID`、`requestCharacteristicUUID` 和 `responseCharacteristicUUID` 的 ObjC 方法仍保留为兼容入口，但当前固定协议 helper 使用公共 C API 中定义的固定 `FFE0/FF03` 通道。

## 7. 典型配网流程

推荐调用顺序：

```text
创建 BLE session
  -> 扫描 BLE 设备
  -> 用户选择目标设备
  -> 优先按地址连接，必要时按名称连接
  -> 查询 MTU 或 characteristic 做基础诊断
  -> 如需同步腕部蓝牙名称，调用 OrbBle_SyncWristBluetoothNames()
  -> 调用 OrbBle_ConfigureWifi()
  -> 轮询调用 OrbBle_RequestIp()
  -> 获取 IP 后断开 BLE 连接
  -> 销毁 session
```

常用超时建议：

```text
BLE scan timeout: 3000-5000 ms
BLE connect timeout: 5000 ms
Wi-Fi provisioning timeout: 15000 ms
IP single request timeout: 1000 ms
IP total wait timeout: 30000 ms
IP poll interval: 1000 ms
```

## 8. 多设备批量配网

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

- `progressHandler` 和 `completion` 都在主队列回调，BLE 工作在调用方线程之外执行；回调应快速返回。
- `deviceAddresses` 不能重复，且必须能匹配新扫描快照中的可连接设备；地址无效或重复时整批失败，`completion` 返回 `ORBBLE_STATUS_DEVICE_NOT_FOUND` 或 `ORBBLE_STATUS_INVALID_ARGUMENT` 和空结果数组。
- `status == ORBBLE_STATUS_OK` 表示所有选中设备都成功；部分设备失败时逐项检查 `results`。
- 并发数固定为 `min(设备数, 5)`，超出的设备自动排队；连接失败按库内常量重试 3 次。
- `ORBBLEBatchProvisioningResult` 携带 `deviceIndex`、`deviceName`、`deviceAddress`、`state`、`status`、`wifiResult`、`reason`、各阶段耗时，以及 `ipResult` 和 `ipAddress`。
- `ORBBLEBatchProvisioningState` 取值：`Queued` / `Connecting` / `Provisioning` / `Succeeded` / `Failed` / `RequestingIPAddress`。
- 该方法不占用 `client` 当前连接；已配网设备在结束后由库自动断开并清理。

## 9. 固定协议说明

当前便捷配网接口使用固定 GATT 通道：

```text
service UUID:                        0000ffe0-0000-1000-8000-00805f9b34fb
Wi-Fi 配网 / IP 查询 characteristic: 0000ff03-0000-1000-8000-00805f9b34fb
Wi-Fi 列表扫描写 characteristic:     0000ff03-0000-1000-8000-00805f9b34fb
Wi-Fi 列表扫描 Notify characteristic:0000ff07-0000-1000-8000-00805f9b34fb
腕部蓝牙同步 characteristic:         0000ff06-0000-1000-8000-00805f9b34fb
```

Wi-Fi 配网接口：

```c
OrbBle_ConfigureWifi(handle, ssid, password, timeout_ms, &response);
```

IP 查询接口：

```c
OrbBle_RequestIp(handle, timeout_ms, &response);
```

腕部蓝牙同步接口：

```c
OrbBle_SyncWristBluetoothNames(handle, device_names, device_count);
```

接口语义：

- API 返回 `ORBBLE_STATUS_OK` 表示 BLE 传输和协议解析成功。
- 配网业务结果看 `OrbBleWifiConfigResponse.result`。
- IP 查询业务结果看 `OrbBleIpResponse.result` 和 `OrbBleIpResponse.ip`。
- 设备接受 Wi-Fi 配置不代表已经拿到 IP，需要继续查询。
- 腕部蓝牙同步成功返回 `ORBBLE_STATUS_OK` 表示设备接受 `FF06` Write Request；设备名数量为 `1..8`，单个名称为 `1..32` 个 UTF-8/ASCII 字节。所需 ATT MTU 按请求实际负载动态校验（负载 + 3 字节），8 个 32 字节名称的最大帧对应 MTU 为 275。

## 10. 真机调试注意事项

- 必须配置 `NSBluetoothAlwaysUsageDescription`。
- 第一次运行时需要允许蓝牙权限。
- BLE 扫描和连接必须在真机验证。
- 不要在主线程执行长时间扫描、连接、配网或 IP 轮询。
- 同一个 `OrbBleHandle` 不要并发执行多个 BLE 操作。
- 配网完成或失败后建议调用 `OrbBle_Disconnect()`。
- App 退出或业务模块释放时调用 `OrbBle_Destroy()`。

## 11. 常见问题

### 11.1 模拟器无法扫描 BLE 设备

这是预期限制。模拟器只能用于验证工程集成、链接和 UI 逻辑，BLE 扫描、连接、GATT 读写、配网和 IP 查询需要真机。

### 11.2 Swift 无法找到 OrbBle 符号

检查：

- `OrbBle.xcframework` 是否已加入目标 Target。
- bridging header 是否包含 `#include <OrbBle/orbble.h>`。
- `SWIFT_OBJC_BRIDGING_HEADER` 是否指向正确文件。
- App 是否链接了 `CoreBluetooth.framework`。

### 11.3 Objective-C 无法导入 OrbBleObjC.h

检查：

- 发布包中是否包含 `include/OrbBle/OrbBleObjC.h`。
- XCFramework headers 是否包含 `OrbBleObjC.h`。
- module map 是否包含 `explicit module ObjC`。
- 源文件是否为 `.m` / `.mm`，而不是纯 C / C++ 文件。

### 11.4 配网成功但没有 IP

配网成功只表示设备接受 Wi-Fi 配置。继续调用 `OrbBle_RequestIp()`，并排查：

- Wi-Fi SSID 和密码是否正确。
- 设备是否支持目标 Wi-Fi 频段。
- 路由器 DHCP 是否分配 IP。
- 设备是否还处于 `CONFIGURING` 状态。

## 12. 集成要点

- 不修改 `include/OrbBle/orbble.h`。
- Swift 可以直接调用 C API。
- Objective-C 可以使用 `ORBBLEClient` 薄封装。
- iOS 发布包必须带 `OrbBle.xcframework`、`orbble.h`、`OrbBleObjC.h` 和 `module.modulemap`。
- BLE 功能以真机测试结果为准。
- 配网和 IP 查询使用当前固定 `FFE0/FF03` helper。
- 多设备并行配网使用 `provisionWiFiBatchWithSSID:...`（见第 8 节），回调在主队列。
- 腕部蓝牙同步使用固定 `FFE0/FF06` 写请求，可通过 C API 或 `ORBBLEClient` 调用。

## 13. 示例

本节给出可直接使用的完整示例，重点演示多设备并行配网。Swift 版本通过 bridging header 调用 C API，Objective-C 版本使用 `ORBBLEClient`。

### 13.1 Swift（C API）并行配网示例

```swift
import Foundation

private let scanTimeoutMs: Int32 = 3000

/// 把 C 固定长度字符数组转成 String。
private func stringFromFixedBuffer<T>(_ buffer: T) -> String {
    var copy = buffer
    return withUnsafeBytes(of: &copy) { rawBuffer in
        let bytes = Array(rawBuffer)
        let end = bytes.firstIndex(of: 0) ?? bytes.count
        guard end > 0 else {
            return ""
        }
        return String(bytes: bytes.prefix(end), encoding: .utf8) ?? ""
    }
}

private func batchStateName(_ state: OrbBleBatchProvisionState) -> String {
    switch state {
    case ORBBLE_BATCH_PROVISION_QUEUED:        return "QUEUED"
    case ORBBLE_BATCH_PROVISION_CONNECTING:    return "CONNECTING"
    case ORBBLE_BATCH_PROVISION_PROVISIONING:  return "PROVISIONING"
    case ORBBLE_BATCH_PROVISION_REQUESTING_IP: return "REQUESTING_IP"
    case ORBBLE_BATCH_PROVISION_SUCCEEDED:     return "SUCCEEDED"
    case ORBBLE_BATCH_PROVISION_FAILED:        return "FAILED"
    default:                                      return "UNKNOWN"
    }
}

/// 进度回调在库的批量工作线程上触发：必须快速返回，不要在这里操作 UI。
private let batchProgress: OrbBleBatchProvisionCallback = { result, _ in
    guard let result = result?.pointee else {
        return
    }
    let name = stringFromFixedBuffer(result.device.device_name)
    print("[\(result.device_index)] \(name) \(batchStateName(result.state))")
}

/// 扫描一次建立快照，并按地址并行配网；返回「地址 -> IP」的成功结果。
func provisionDevices(addresses: [String], ssid: String, password: String) -> [String: String] {
    var snapshot: OrbBleScanSnapshot?
    var status = OrbBle_CreateScanSnapshot(scanTimeoutMs, &snapshot)
    guard status == ORBBLE_STATUS_OK, let snapshot = snapshot else {
        print("OrbBle_CreateScanSnapshot failed: \(status)")
        return [:]
    }
    defer { OrbBle_DestroyScanSnapshot(snapshot) }

    var deviceCount = 0
    status = OrbBle_GetScanSnapshotDevices(snapshot, nil, &deviceCount)
    guard status == ORBBLE_STATUS_OK, deviceCount > 0 else {
        print("no BLE device found: \(status)")
        return [:]
    }

    var devices = [OrbBleDeviceInfo](repeating: OrbBleDeviceInfo(), count: deviceCount)
    status = OrbBle_GetScanSnapshotDevices(snapshot, &devices, &deviceCount)
    guard status == ORBBLE_STATUS_OK else {
        print("OrbBle_GetScanSnapshotDevices failed: \(status)")
        return [:]
    }

    // 地址必须来自本次快照中的可连接设备，且不能重复。
    var selected = [Int]()
    for address in addresses {
        guard let index = devices.firstIndex(where: {
            $0.is_connectable != 0 && stringFromFixedBuffer($0.device_address) == address
        }) else {
            print("address not found in scan snapshot: \(address)")
            return [:]
        }
        guard !selected.contains(index) else {
            print("duplicated address: \(address)")
            return [:]
        }
        selected.append(index)
    }

    var results = [OrbBleBatchProvisionResult](repeating: OrbBleBatchProvisionResult(),
                                                  count: selected.count)
    var resultCount = selected.count

    status = selected.withUnsafeBufferPointer { indexBuffer in
        ssid.withCString { ssidPointer in
            password.withCString { passwordPointer in
                var request = OrbBleBatchProvisionRequest(
                    device_indices: indexBuffer.baseAddress,
                    device_count: selected.count,
                    ssid: ssidPointer,
                    password: passwordPointer
                )
                return withUnsafeMutablePointer(to: &request) { requestPointer in
                    results.withUnsafeMutableBufferPointer { resultBuffer in
                        OrbBle_ProvisionWifiBatch(snapshot, requestPointer,
                                                     resultBuffer.baseAddress, &resultCount,
                                                     batchProgress, nil)
                    }
                }
            }
        }
    }

    var provisioned = [String: String]()
    for index in 0..<resultCount {
        let result = results[index]
        let name = stringFromFixedBuffer(result.device.device_name)
        if result.state == ORBBLE_BATCH_PROVISION_SUCCEEDED {
            let ip = stringFromFixedBuffer(result.ip)
            provisioned[stringFromFixedBuffer(result.device.device_address)] = ip
            print("\(name) -> \(ip)")
        } else {
            let reason = stringFromFixedBuffer(result.reason)
            print("\(name) failed: status=\(result.status) reason=\(reason)")
        }
    }

    if status != ORBBLE_STATUS_OK {
        print("batch status=\(status), \(provisioned.count)/\(selected.count) device(s) succeeded")
    }
    return provisioned
}
```

调用时必须离开主线程：

```swift
DispatchQueue.global(qos: .userInitiated).async {
    let provisioned = provisionDevices(addresses: addresses,
                                       ssid: "MyWiFi",
                                       password: "MyPassword")
    DispatchQueue.main.async {
        // 回到主线程刷新界面。
    }
}
```

要点说明：

- 批量配网不需要 `OrbBleHandle`：快照携带原生外设对象，库内部为每台设备建立独立会话，结束后自动断开并清理连接。
- 该调用会阻塞直到所有选中设备到达终态（每台设备最多等待约 30 秒 IP 窗口），必须在后台队列执行。
- `out_results` 容量必须 >= 设备数；这里用 `selected.count` 分配，库返回的 `resultCount` 才是实际写入数量。
- `OrbBle_CreateScanSnapshot()` 只做一次扫描，地址索引在快照生命周期内稳定；用 `defer` 保证 `OrbBle_DestroyScanSnapshot()` 一定执行。
- 回调只是过程通知，权威结果以 `results` 数组为准。

### 13.2 Objective-C（ORBBLEClient）并行配网示例

```objc
#import <OrbBle/OrbBleObjC.h>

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
                           // 主队列回调，可以直接更新界面，但要快速返回。
                           NSLog(@"[%lu] %@ state=%ld", (unsigned long)result.deviceIndex,
                                 result.deviceName, (long)result.state);
                       }
                            completion:^(OrbBleStatus status,
                                         NSArray<ORBBLEBatchProvisioningResult *> *results) {
                                for (ORBBLEBatchProvisioningResult *result in results) {
                                    if (result.state == ORBBLEBatchProvisioningStateSucceeded) {
                                        NSLog(@"%@ -> %@", result.deviceName, result.ipAddress);
                                    } else {
                                        NSLog(@"%@ failed: status=%d reason=%@",
                                              result.deviceName, (int)result.status, result.reason);
                                    }
                                }
                                NSLog(@"batch status=%d, results=%lu", (int)status,
                                      (unsigned long)results.count);
                            }];
}
```

`ORBBLEBatchProvisioningState` 取值与 C API 的 `OrbBleBatchProvisionState` 一一对应：`Queued` / `Connecting` / `Provisioning` / `Succeeded` / `Failed` / `RequestingIPAddress`。地址无法匹配快照中的可连接设备时整批失败，`completion` 返回 `ORBBLE_STATUS_DEVICE_NOT_FOUND` 并给出空结果数组。
