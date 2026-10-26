# Windows 原生后端（M3）

扩展点：实现 `orb::ble::IBleBackend`、`IBleAdapter` 和 `IBlePeripheral`，通过 `BackendFactory` 选择。当前未实现，`native` 配置会明确报错。

使用 WinRT，覆盖适配器、广播更新、连接、GATT、通知、MTU；采用 MTA 专用任务队列，整合 `src/bindings/c/OrbBleApi.cpp` 中的既有 HRESULT 兜底和 `src/vendor/orbble/.../OperationDeadline.h` 的行为契约。后端完成并通过基线回归后，再移除对应过渡链接输入。
