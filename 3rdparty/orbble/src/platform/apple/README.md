# Apple 原生后端（P6-M / iOS）

## 实现状态

已按自研方案完成 macOS / iOS CoreBluetooth 后端：

- `CoreBluetoothBackend.mm`：`AppleAdapter` 持有 `CBCentralManager`，扫描结果保存原生 `CBPeripheral` 引用；`ApplePeripheral` 持有 `CBPeripheral` 和 `CBPeripheralDelegate`，实现连接、服务/特征发现、读、写请求/命令、通知订阅、断连与 MTU 查询。
- 委托回调运行在独立串行队列，只更新 pending slot 并立即返回；调用线程在 slot 上等待，不阻塞 CoreBluetooth 队列。
- `CoreBluetoothSupport`：UUID、opaque ID、属性位映射的纯 C++ 辅助函数，供离线检查复用。
- 设备标识保持 Apple opaque UUID，不解析 MAC；MTU 按 Apple 基线返回写容量 + 3 字节 ATT 头。

## 编译与依赖

- 语言级别：默认 C++11 + Objective-C++；构建传 `-DORBBLE_CXX_STANDARD=17` 可切换自研代码（ARC 由 `src/platform/apple/CMakeLists.txt` 显式开启）。
- 依赖：CoreBluetooth、Foundation；macOS 额外链接 IOBluetooth（iOS 不链接）。
- CMake：`-DORBBLE_BACKEND=native`，CMake 自动选择 `src/platform/apple`。
- 离线检查：`checks/apple/AppleSupportChecks.cpp`（纯 C++，无硬件依赖）。

## 已验证项

- `checks/cxx11_compliance.ps1` 通过。
- MSVC 对 `CoreBluetoothSupport.cpp` / `AppleSupportChecks.cpp` 语法检查通过。
- Windows native 构建 `build/p3w` 与 `ctest` 6/6 通过，确认无跨平台回归。

## 真机验证缺口

本机无法编译 Objective-C++ / 无法运行 Xcode，以下项必须补齐：

1. macOS / iOS 完整 CMake + Xcode 编译。
2. `AppleSupportChecks` 离线测试。
3. 真实设备扫描、连接、服务发现、读/写、通知、MTU 回归。
4. macOS 与 iOS 的 Info.plist 权限声明、后台模式与 XCFramework 打包链路验证。
