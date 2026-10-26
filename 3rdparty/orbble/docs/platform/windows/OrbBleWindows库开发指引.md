# OrbBle Windows 库开发指引

本文面向需要在 Windows 应用中集成 `OrbBle` 公共库的开发者，说明如何使用该库完成 BLE 扫描、设备连接、Wi-Fi 配网、IP 查询、腕部蓝牙同步和资源释放。

`OrbBle` 对外提供稳定的 C ABI，应用侧只需要依赖公共头文件和平台发布包，不需要直接调用 Windows、Linux、Android 或 iOS 的底层 BLE API。

## 1. 库能力概览

`OrbBle` 主要提供以下能力：

- 扫描附近 BLE 设备。
- 实时扫描（回调式，设备出现或更新时即时回调）。
- 获取设备名称、地址、RSSI 和是否可连接。
- 按设备地址或设备名称连接 BLE 外设。
- 查询连接状态、MTU 和 GATT characteristic 列表。
- 读取和写入 characteristic。
- 等待 notification / indication。
- 使用固定协议 helper 完成 Wi-Fi 配网。
- 配网后查询设备 IP。
- 扫描快照与多设备并行配网（`OrbBle_CreateScanSnapshot()` / `OrbBle_ProvisionWifiBatch()`）。
- 扫描设备侧 Wi-Fi 列表（固定 `FF03` 写 + `FF07` Notify 通道）。
- 使用固定 `FFE0/FF06` 通道同步腕部蓝牙名称列表。
- 通过状态码和 `OrbBle_GetLastError()` 获取错误详情。

通用 GATT 读写与通知等待接口（`OrbBle_Read()`、`OrbBle_WriteRequest()`、`OrbBle_WriteCommand()`、`OrbBle_WaitForNotification()` 等）以及协议层接口（`OrbBle_ProtocolConfigureChannel()`、`OrbBle_ProtocolTransceive()`、`OrbBle_SetWifiConfig()`、`OrbBle_GetIpAddress()`）均已在 `orbble.h` 中提供；本文以扫描和配网主线为主，完整签名见公共头文件。

推荐应用侧将 BLE 流程封装在独立模块中，而不是在 UI 或业务页面中直接分散调用 `OrbBle_*`。

## 2. 集成和部署

Windows 预编译包通常包含：

```text
include/OrbBle/orbble.h
lib/OrbBle.lib
bin/OrbBle.dll
```

编译时需要：

- 将 `include/` 加入头文件搜索路径。
- 链接 `lib/OrbBle.lib`。
- 在代码中包含 `OrbBle/orbble.h`。

运行时需要：

- 将 `OrbBle.dll` 放到应用可执行文件同级目录，或放到系统能够搜索到的 DLL 路径。

最小运行布局示例：

```text
your_app.exe
OrbBle.dll
```

## 3. 推荐分层

建议应用侧按以下方式组织代码：

```text
UI / command layer
  -> provisioning workflow
    -> OrbBle wrapper
      -> OrbBle C API
```

各层职责：

- UI / command layer：收集用户输入，展示状态和日志，启动后台任务。
- provisioning workflow：编排扫描、连接、配网、IP 轮询和清理。
- OrbBle wrapper：封装 C API、错误转换、日志字段和资源生命周期。
- OrbBle C API：执行平台 BLE 操作和协议 helper。

这种分层可以避免 UI 线程直接阻塞，也方便在不同应用中复用配网流程。

## 4. 典型配网流程

推荐调用顺序：

```text
创建 BLE session
  -> 扫描 BLE 设备
  -> 选择目标设备
  -> 优先按地址连接，必要时按名称回退
  -> 校验连接状态、MTU、characteristic 列表
  -> 下发 Wi-Fi SSID 和密码
  -> 轮询查询设备 IP
  -> 断开 BLE 外设连接
  -> 使用 IP 进入后续业务流程
  -> 应用退出时销毁 BLE session
```

常用超时建议：

```text
BLE scan timeout: 3000-5000 ms
BLE connect timeout: 5000 ms
Wi-Fi provisioning timeout: 15000 ms
IP request timeout: 1000 ms
IP total wait timeout: 30000 ms
IP poll interval: 1000 ms
```

实际产品可以根据设备广播周期、网络环境和用户体验调整这些值。

## 5. 句柄生命周期

`OrbBle` 使用不透明句柄表示一次 BLE session：

```c
typedef void* OrbBleHandle;
```

创建 session：

```c
OrbBleHandle handle = NULL;
OrbBleStatus status = OrbBle_Create(&handle);
```

释放 session：

```c
OrbBle_Disconnect(handle);
OrbBle_Destroy(handle);
handle = NULL;
```

使用建议：

- 第一次执行扫描或配网前创建 handle。
- 同一业务模块可以复用一个 handle，减少重复初始化成本。
- 单次配网结束后应断开 BLE 外设连接。
- 应用或模块退出时再销毁 handle。
- 不要在同一个 handle 上并发执行多个 BLE 操作。

## 6. 扫描 BLE 设备

扫描接口：

```c
OrbBleStatus OrbBle_ScanDevices(
    OrbBleHandle handle,
    int scan_timeout_ms,
    OrbBleDeviceInfo* items,
    size_t* item_count);
```

该接口采用两阶段调用模式：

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

扫描结果结构：

```c
typedef struct OrbBleDeviceInfo {
    char device_name[256];
    char device_address[64];
    int16_t rssi;
    uint8_t is_connectable;
} OrbBleDeviceInfo;
```

应用侧建议：

- 优先展示 `is_connectable != 0` 的设备；Windows 上库不会以该标志为前置条件过滤连接目标，它只作为展示参考。
- 如果目标设备有固定名称前缀，可以在应用侧过滤。
- 扫描结果的顺序不保证，需要按 RSSI 展示时请在应用侧自行排序（可参考 `OrbBleScanDemo` 的做法）。
- 多设备环境中应保留并展示设备地址，避免同名设备混淆。
- 如果第二阶段返回 `ORBBLE_STATUS_BUFFER_TOO_SMALL`，按 `item_count` 扩容后重试。

默认行为说明：

- 库默认过滤掉无名称的广播设备，扫描结果中不会出现空名称设备；如需查看全部设备，可在启动应用前设置环境变量 `ORBBLE_ALLOW_UNNAMED_SCAN_RESULTS=1`。
- 30 秒内再次调用扫描接口，或在该窗口内调用 `OrbBle_ConnectByAddress()` / `OrbBle_ConnectByName()`，会直接复用最近一次扫描结果，不会重新扫描。

### 6.1 实时扫描（回调式）

需要在扫描过程中逐个展示结果时，可使用实时扫描接口：

```c
typedef void (*OrbBleScanResultCallback)(
    const OrbBleDeviceInfo* device,
    OrbBleScanEventType event_type,   /* ORBBLE_SCAN_EVENT_FOUND / ORBBLE_SCAN_EVENT_UPDATED */
    void* user_data);

OrbBleStatus OrbBle_ScanDevicesRealtime(
    OrbBleHandle handle,
    int scan_timeout_ms,
    OrbBleScanResultCallback callback,
    void* user_data,
    OrbBleDeviceInfo** out_items,
    size_t* out_item_count);
```

使用规则：

- 回调可能在库的后台工作线程中触发，必须快速返回，不要在回调中阻塞或弹 UI。
- 不要在回调内用同一个 handle 调用任何 `OrbBle_*` API；需要后续 BLE 操作时，等实时扫描调用返回后再执行。
- `out_items` 非 `NULL` 时，库在扫描结束后返回去重后的结果数组，必须用 `OrbBle_FreeMemory()` 释放；不需要结果数组时可传 `NULL`。
- 实时回调同样遵循默认的无名称设备过滤。

## 7. 选择和连接设备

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

推荐策略：

1. 用户或业务逻辑先从扫描列表中选择目标设备。
2. 如果扫描结果中有设备地址，优先调用 `OrbBle_ConnectByAddress()`。
3. 如果按地址连接失败，并且有设备名称，再尝试 `OrbBle_ConnectByName()`。
4. 连接前可以先调用 `OrbBle_Disconnect()`，确保旧连接状态被清理。

连接成功后建议做基础验证：

```c
int connected = 0;
uint16_t mtu = 0;
size_t characteristic_count = 0;

OrbBle_IsConnected(handle, &connected);
OrbBle_GetMtu(handle, &mtu);
OrbBle_ListCharacteristics(handle, NULL, &characteristic_count);
```

这些检查可以帮助确认：

- BLE 库认为设备仍处于连接状态。
- GATT 链路已经建立。
- 设备服务枚举正常。

## 8. Wi-Fi 配网

Wi-Fi 配网接口：

```c
OrbBleStatus OrbBle_ConfigureWifi(
    OrbBleHandle handle,
    const char* ssid,
    const char* password,
    int timeout_ms,
    OrbBleWifiConfigResponse* response);
```

响应结构：

```c
typedef struct OrbBleWifiConfigResponse {
    uint8_t result;
    char reason[65];
} OrbBleWifiConfigResponse;
```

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
}
else if (response.result != 0) {
    // 设备拒绝配网或设备端配网失败，原因见 response.reason。
}
else {
    // 设备已接受 Wi-Fi 配置。
}
```

关键语义：

- `status == ORBBLE_STATUS_OK` 只表示 BLE 通信和协议解析成功。
- `response.result == 0` 表示设备接受 Wi-Fi 配置。
- 设备接受 Wi-Fi 配置不代表已经连接路由器，也不代表已经拿到 IP。
- 日志中可以记录 SSID，但不要记录明文密码。

## 9. 查询设备 IP

配网请求成功后，需要继续通过 BLE 查询设备 IP。

接口：

```c
OrbBleStatus OrbBle_RequestIp(
    OrbBleHandle handle,
    int timeout_ms,
    OrbBleIpResponse* response);
```

响应结构：

```c
typedef enum OrbBleIpResult {
    ORBBLE_IP_RESULT_SUCCESS = 0,
    ORBBLE_IP_RESULT_NOT_CONFIGURED = 1,
    ORBBLE_IP_RESULT_CONFIGURING = 2,
    ORBBLE_IP_RESULT_CONFIGURE_FAILED = 3
} OrbBleIpResult;

typedef struct OrbBleIpResponse {
    uint8_t result;
    char ip[33];
    char reason[33];
} OrbBleIpResponse;
```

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

    Sleep(1000);
}
```

成功条件：

```c
response.result == ORBBLE_IP_RESULT_SUCCESS && response.ip[0] != '\0'
```

如果长时间无法获取 IP，通常需要排查：

- Wi-Fi SSID 或密码是否正确。
- 设备是否支持目标 Wi-Fi 频段和加密方式。
- 路由器 DHCP 是否给设备分配 IP。
- 设备与后续业务客户端是否处于可达网络。
- 设备是否持续返回 `CONFIGURING` 或 `CONFIGURE_FAILED`。

## 10. 多设备并行配网（扫描快照 + 批量配网）

需要同时给多台设备配网时，可以使用扫描快照和批量配网接口，避免逐台串行“扫描-连接-下发 Wi-Fi 配置-轮询 IP”。完整用法可参考 `examples/MultiDeviceWifiConfigDemo.cpp`。

### 10.1 扫描快照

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

### 10.2 批量配网接口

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
- 回调会在批量工作线程上并发触发，必须快速返回，不要在回调中阻塞或操作 UI。
- 并发数固定为 `min(设备数, 5)`，超出的设备自动排队，工作线程空闲后立即接续；连接失败按库内常量重试 3 次（不可配置），重试可能触发合并重扫。
- 设备数超过并发数时：先按并发数完成所有连接和 Wi-Fi 配置下发（已接受的连接被保留），全部 setup 任务结束后统一轮询 IP；共享的 30 秒 IP 窗口在全局 setup 屏障后开始，首轮会等待每台设备的 Wi-Fi 配置接受时间满 3 秒。轮询线程切换设备时，前后两次查询之间至少间隔 100 ms。
- 设备数不超过并发数时：每台设备独立完成连接、Wi-Fi 配置下发和 IP 轮询，互不等待；各自的 30 秒 IP 窗口从自己的 Wi-Fi 配置接受时间开始，带 3 秒初始延迟。
- 两种模式下，30 秒窗口只限制新的 IP 查询；窗口截止前已发起的查询保留完整 5 秒事务超时，其结果即使晚于窗口到期也会被处理。每台设备保留独立退避策略，结束后立即清理连接。
- 进入过 CONNECTING 的设备在终态回调前都会被显式断开并销毁会话，连接失败时也是如此。
- Windows 上连接重试共享 60 秒预算，单次原生尝试最多 30 秒用于设备获取和服务发现；清理阶段可能晚于逻辑截止时间，这是等待原生取消完成的预期行为。

调用示例：

```c
OrbBleScanSnapshot snapshot = NULL;
OrbBleStatus status = OrbBle_CreateScanSnapshot(3000, &snapshot);
if (status != ORBBLE_STATUS_OK) {
    return;
}

size_t count = 0;
OrbBle_GetScanSnapshotDevices(snapshot, NULL, &count);
/* 按两阶段模式取回设备列表后，从中选择要配网的设备索引 */

size_t selected[] = {0, 1, 2};
OrbBleBatchProvisionRequest request = {0};
request.device_indices = selected;
request.device_count = 3;
request.ssid = "MyWiFi";
request.password = "MyPassword";

OrbBleBatchProvisionResult results[3];
size_t result_count = 3;

status = OrbBle_ProvisionWifiBatch(
    snapshot, &request, results, &result_count,
    BatchProvisionCallback, NULL);

OrbBle_DestroyScanSnapshot(snapshot);
```

## 11. 配网结束后的 BLE 连接释放

配网流程结束后建议立即断开 BLE 外设连接：

```c
OrbBle_Disconnect(handle);
```

这样做有几个原因：

- 避免设备长期保持 BLE 连接。
- 释放系统 BLE 连接资源。
- 允许后续扫描或其他客户端重新连接设备。
- 配网后主要业务通常会切换到 Wi-Fi/IP 通道。

注意区分“断开连接”和“销毁 session”：

```text
OrbBle_Disconnect(handle)  只断开当前外设连接，handle 仍可复用
OrbBle_Destroy(handle)     销毁整个 BLE session，handle 不可再用
```

推荐资源边界：

- 单次配网成功或失败后：调用 `OrbBle_Disconnect()`。
- 应用或 BLE 模块退出时：调用 `OrbBle_Disconnect()` 后再调用 `OrbBle_Destroy()`。
- 如果后续还要继续扫描或再次配网，可以保留 handle，不必立刻 `Destroy`。

## 12. 固定配网协议说明

如果使用 `OrbBle_ConfigureWifi()`、`OrbBle_RequestIp()` 和 `OrbBle_ScanWifi()` helper，应用侧无需手动拼接 GATT payload。了解协议有助于联调设备端；各命令帧的完整字节布局见 `docs/protocol/BLE设备通信协议设计文档.md`。

固定 GATT 通道：

```text
service UUID:                        0000ffe0-0000-1000-8000-00805f9b34fb
Wi-Fi 配网 / IP 查询 characteristic: 0000ff03-0000-1000-8000-00805f9b34fb
Wi-Fi 列表扫描写 characteristic:     0000ff03-0000-1000-8000-00805f9b34fb
Wi-Fi 列表扫描 Notify characteristic:0000ff07-0000-1000-8000-00805f9b34fb
腕部蓝牙同步 characteristic:         0000ff06-0000-1000-8000-00805f9b34fb
```

Wi-Fi 配网命令携带固定长度的 SSID 字段和 password 字段，设备按固定长度返回结果和原因文本。IP 查询命令无附加数据，设备返回结果码、IP 文本和原因文本。

Wi-Fi 列表扫描：

```c
typedef struct OrbBleWifiScanResult {
    char ssid[ORBBLE_A003_MAX_SSID_LENGTH + 1];
} OrbBleWifiScanResult;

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

`ssid_prefix` 为 `NULL` 或空字符串时不筛选；非空时必须是最长 16 字节且不含 NUL 的 UTF-8 前缀。`scan_time_seconds` 有效范围为 `1..60` 秒，`fragment_size` 有效范围为 `8..509` 字节；这两个参数必须显式传入，头文件中的参考宏 `ORBBLE_A003_DEFAULT_SCAN_TIME_SECONDS`（2 秒）和 `ORBBLE_A003_FRAGMENT_SIZE`（64 字节）可作为应用侧调用值使用。库固定生成 24 字节请求：指令前缀 + Scan Time + Fragment Size + 16 字节 Prefix。库先按 UUID 查找并订阅 `FF07`，订阅成功后才在 `FF03` 上发起 Write Request，随后按 Fragment Index 收齐并重组连续的 Notify 分片。`timeout_ms <= 0` 时第一片默认等待 `scan_time_seconds + 10` 秒，后续分片间隔默认等待 1000 ms。

```c
OrbBleWifiScanResult* results = NULL;
size_t result_count = 0;
uint8_t device_status_code = 0;

OrbBleStatus status = OrbBle_ScanWifi(
    handle, NULL, 2, 64, 0, &results, &result_count, &device_status_code);
if (status == ORBBLE_STATUS_OK) {
    for (size_t index = 0; index < result_count; ++index) {
        printf("SSID[%zu]: %s\n", index, results[index].ssid);
    }
    OrbBle_FreeMemory(results);
} else if (status == ORBBLE_STATUS_REMOTE_ERROR) {
    printf("Device Wi-Fi scan status: %u\n", device_status_code);
}
```

应用不应保存或硬编码 GATT 属性 handle；Windows SDK 和库内部均使用 Service UUID 与 Characteristic UUID 查找特征。`ORBBLE_STATUS_PROTOCOL_ERROR` 表示收到的分片不符合长度、分片字段、SSID 边界或 UTF-8 约束。

文本字段按 ASCII / UTF-8 字节写入，右侧使用 `0x00` 填充。SSID 和密码长度限制按字节计算，不按字符数计算。

腕部蓝牙同步命令：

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

腕部蓝牙同步使用一次 `FF06` Write Request 完成同步。`device_count` 必须为 `1..8`，单个设备名必须为 `1..32` 个 UTF-8/ASCII 字节；成功返回 `ORBBLE_STATUS_OK` 表示设备接受该次写请求，失败原因通过 `OrbBle_GetLastError()` 读取。最大 payload 对应的 ATT MTU 要求为 `275`，库会按当前实际 payload 校验所需 MTU。

## 13. 错误处理

所有 API 都返回 `OrbBleStatus`。失败时可以调用 `OrbBle_GetLastError()` 获取详细错误文本。

错误文本读取方式：

```c
size_t required = 0;
OrbBle_GetLastError(handle, NULL, 0, &required);

if (required > 0) {
    char* text = (char*)malloc(required);
    if (OrbBle_GetLastError(handle, text, required, &required) == ORBBLE_STATUS_OK) {
        printf("BLE error: %s\n", text);
    }
    free(text);
}
```

常见状态含义：

```text
ORBBLE_STATUS_INVALID_ARGUMENT      参数错误，例如空指针或字段过长
ORBBLE_STATUS_ADAPTER_NOT_FOUND     没有找到蓝牙适配器
ORBBLE_STATUS_DEVICE_NOT_FOUND      没有找到目标设备
ORBBLE_STATUS_NOT_CONNECTED         当前 handle 未连接设备
ORBBLE_STATUS_BUFFER_TOO_SMALL      输出数组或字符串缓冲区不足
ORBBLE_STATUS_BLUETOOTH_UNAVAILABLE 蓝牙不可用
ORBBLE_STATUS_OPERATION_FAILED      平台 BLE 或 GATT 操作失败
ORBBLE_STATUS_TIMEOUT               操作超时
ORBBLE_STATUS_PROTOCOL_ERROR        协议响应格式不符合预期
ORBBLE_STATUS_REMOTE_ERROR          设备端返回错误
ORBBLE_STATUS_NOT_CONFIGURED        业务前置条件未配置
```

错误处理建议：

- 先判断 API 返回的 `OrbBleStatus`。
- 对 `OrbBle_ConfigureWifi()`，再判断 `response.result`。
- 对 `OrbBle_RequestIp()`，再判断 `response.result` 和 `response.ip`。
- 对 `OrbBle_ScanWifi()`，成功时释放 `results`；`ORBBLE_STATUS_REMOTE_ERROR` 时读取 `device_status_code`。
- 日志中不要输出 Wi-Fi 密码。
- 失败日志应包含 API 名称、状态码和 `GetLastError` 文本。

## 14. 线程和 UI 注意事项

BLE 扫描、连接、配网和 IP 查询都可能阻塞。应用侧建议：

- 在后台线程执行 `OrbBle_ScanDevices()`、`OrbBle_ConnectByAddress()`、`OrbBle_ConfigureWifi()` 等阻塞调用。
- UI 线程只负责展示状态、日志和进度。
- 同一个 handle 上不要并发执行多个 BLE 操作。
- 配网过程中避免同时启动其他会改变设备连接状态的流程。
- 所有阻塞调用都应设置合理 timeout。

## 15. 最小 C API 示例

下面示例展示公共库层面的最小调用顺序。实际产品中建议再封装错误处理、日志和线程调度。

```c
OrbBleHandle handle = NULL;
OrbBleStatus status = OrbBle_Create(&handle);
if (status != ORBBLE_STATUS_OK) {
    return;
}

size_t count = 0;
status = OrbBle_ScanDevices(handle, 5000, NULL, &count);
if (status != ORBBLE_STATUS_OK || count == 0) {
    goto cleanup;
}

OrbBleDeviceInfo* devices =
    (OrbBleDeviceInfo*)malloc(sizeof(OrbBleDeviceInfo) * count);
status = OrbBle_ScanDevices(handle, 5000, devices, &count);
if (status != ORBBLE_STATUS_OK) {
    free(devices);
    goto cleanup;
}

const char* address = devices[0].device_address;
status = OrbBle_ConnectByAddress(handle, address, 5000);
free(devices);
if (status != ORBBLE_STATUS_OK) {
    goto cleanup;
}

OrbBleWifiConfigResponse wifi = {0};
status = OrbBle_ConfigureWifi(handle, "MyWiFi", "MyPassword", 15000, &wifi);
if (status != ORBBLE_STATUS_OK || wifi.result != 0) {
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
    Sleep(1000);
}

cleanup:
OrbBle_Disconnect(handle);
OrbBle_Destroy(handle);
```

## 16. 集成要点

- 运行时部署 `OrbBle.dll`。
- 使用两阶段 `OrbBle_ScanDevices()` 获取扫描结果；需要边扫边显示时使用 `OrbBle_ScanDevicesRealtime()`，回调内不得操作同一 handle，结果数组用 `OrbBle_FreeMemory()` 释放。
- 扫描默认过滤无名称设备，可用环境变量 `ORBBLE_ALLOW_UNNAMED_SCAN_RESULTS=1` 关闭。
- 多设备环境中优先按 address 连接。
- 连接后建议查询 `IsConnected`、`GetMtu`、`ListCharacteristics` 做诊断确认。
- `OrbBle_ConfigureWifi()` 成功不代表已经拿到 IP。
- 必须通过 `OrbBle_RequestIp()` 轮询获取设备 IP。
- 多设备并行配网使用扫描快照和 `OrbBle_ProvisionWifiBatch()`（见第 10 节），并发固定为 `min(设备数, 5)`，超出部分自动排队；阻塞调用应放在非 UI 线程，回调中不得阻塞或操作 UI。
- 配对功能使用 `OrbBle_SyncWristBluetoothNames()`，成功语义是 `FF06` 写请求被设备接受。
- 单次配网结束后调用 `OrbBle_Disconnect()`。
- 应用退出时调用 `OrbBle_Destroy()`。
- BLE 阻塞操作不要放在 UI 线程执行。

## 17. 示例

本节给出可直接编译运行的完整示例。单设备流程的最小调用顺序见第 15 节，这里重点演示多设备并行配网（扫描快照 + `OrbBle_ProvisionWifiBatch()`）。

### 17.1 多设备并行配网完整示例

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

要点说明：

- 批量配网不需要 `OrbBleHandle`：快照携带原生外设对象，库内部为每台设备建立独立会话，结束后自动断开并清理连接。
- `out_results` 容量必须 >= `device_count`，否则返回 `ORBBLE_STATUS_BUFFER_TOO_SMALL` 且不做任何配网；结果按 `device_indices` 顺序写入。
- 回调只是过程通知，权威结果以 `out_results` 为准；两者同时使用时，终态回调先于函数返回。
- 并发数固定为 `min(设备数, 5)`，超出的设备自动排队；每台设备的 IP 等待窗口为 30 秒，因此整批耗时可能较长。
- 该调用会阻塞，GUI 程序中必须放到非 UI 线程执行；`OrbBle_DestroyScanSnapshot()` 要在所有批量操作结束后再调用。

### 17.2 示例输出

```text
Found 3 device(s):
  [0] Orb-Wrist-A              01:23:45:67:89:A0 rssi=-52 connectable=yes
  [1] Orb-Wrist-B              01:23:45:67:89:A1 rssi=-61 connectable=yes
  [2] Orb-Wrist-C              01:23:45:67:89:A2 rssi=-70 connectable=yes
[0] Orb-Wrist-A              QUEUED         total=0 ms
[1] Orb-Wrist-B              QUEUED         total=0 ms
[2] Orb-Wrist-C              QUEUED         total=0 ms
[0] Orb-Wrist-A              CONNECTING     total=1815 ms
[1] Orb-Wrist-B              CONNECTING     total=2247 ms
[0] Orb-Wrist-A              PROVISIONING   total=4023 ms
[1] Orb-Wrist-B              REQUESTING_IP  total=6318 ms
[0] Orb-Wrist-A              SUCCEEDED      total=7842 ms ip=192.168.1.23
[1] Orb-Wrist-B              SUCCEEDED      total=9104 ms ip=192.168.1.24
[2] Orb-Wrist-C              FAILED         total=31566 ms status=8 reason=IP request timed out

Batch status=7, results=3/3
  [0] Orb-Wrist-A              SUCCEEDED      status=0 ip=192.168.1.23
  [1] Orb-Wrist-B              SUCCEEDED      status=0 ip=192.168.1.24
  [2] Orb-Wrist-C              FAILED         status=8 reason=IP request timed out
```

批量返回 `ORBBLE_STATUS_OPERATION_FAILED` 而逐设备结果中有成功项时，属于“部分设备失败”的预期情况，业务侧应按 `out_results` 逐项处理，而不是只看批量返回值。

### 17.3 编译与运行

```bat
cl /nologo /W4 /I include MultiDeviceProvision.c /link OrbBle.lib
MultiDeviceProvision.exe "MyWiFi" "MyPassword" 0 1 2
```

运行前把 `OrbBle.dll` 放到可执行文件同级目录，或加入 `PATH`。程序参数为 SSID、密码以及要配网的设备索引（对应扫描输出中的方括号编号），最多支持 8 台设备同时提交。
