# Windows 原生后端

实现 `orb::ble::IBleBackend`、`IBleAdapter` 和 `IBlePeripheral`，由 `BackendFactory` 在
`ORBBLE_BACKEND=native` + `_WIN32` 时选择。

## 技术选型

- **WRL + 原生 ABI**：只 include `wrl/client.h`、`wrl/wrappers/corewrappers.h` 与
  `windows.devices.bluetooth*.h`，不使用 C++/WinRT，因此本目录默认停留在 C++11；
  构建传 `-DORBBLE_CXX_STANDARD=17` 可切换自研代码到 C++17。
- **专用 MTA 线程**：`MtaExecutor` 持有一个 `RoInitialize(RO_INIT_MULTITHREADED)` 线程，
  所有 WinRT 调用与事件重投都在该线程执行；调用方线程只做排队与等待。
- **绝对 deadline**：`DeadlineScope` 把调用方预算写入线程局部，`WaitForAsync` 用它限制
  每个异步调用；清理路径用 `CleanupDeadlineScope` 解除预算限制，保证资源一定释放。

## 行为契约

| 项 | 语义 |
|---|---|
| 扫描 | `BluetoothLEAdvertisementWatcher`（Active），合并同一地址的多次广播，`connectable` 为 OR 累积 |
| 连接 | `IBluetoothLEDeviceStatics2::FromBluetoothAddressWithBluetoothAddressTypeAsync`，按 Public → Random → Unspecified 顺序重试，直到拿到非空句柄 |
| 地址类型 | 从 `IBluetoothLEAdvertisementReceivedEventArgs2::get_BluetoothAddressType` 读取；连接成功后用 `IBluetoothLEDevice2` 校正 |
| MTU | `IGattSession::get_MaxPduSize() - 3`，未连接返回 0 |
| 空 GATT 树 | `OperationFailed`（不是 `DeviceNotFound`） |
| 通知 | `add_ValueChanged` + CCCD `Notify`/`Indicate`；回调经 `CallbackGate` 重投到 MTA 后派发 |
| 断开 | 反注册订阅、关闭 gate、清 `MaintainConnection`、释放服务与设备句柄 |

## 已知限制

- Windows 对“设备不存在”返回 **`S_OK` + 空句柄**，只能用候选地址类型重试来兜底；三类都
  为空才报 `DeviceNotFound`。
- 沙箱/受限令牌环境下设备访问会被拒绝：`FromBluetoothAddress*` 返回 `S_OK` 但空句柄，
  AQS 查询返回 `0x80070005`。真机验证必须在普通用户会话中运行。
- 订阅只验证到 CCCD 写入成功；通知内容依赖设备主动上报。

## 检查

- `NativeBackendSmoke`：无硬件也能跑，`ORBBLE_WINDOWS_LIVE_SCAN=1` 时做 3 秒真实扫描。
- `NativeBackendGatt <address> [service characteristic [subscribe-seconds]]`：手动真机工具，
  连接 → 列服务 →（可选）读取或订阅 → 断开。
