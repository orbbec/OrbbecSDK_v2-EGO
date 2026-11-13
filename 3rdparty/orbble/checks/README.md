# 离线检查说明

所有检查都不需要蓝牙硬件，默认随 `ORBBLE_BUILD_CHECKS=ON` 构建（`ORBBLE_BACKEND` 默认 `native`）。

## 通用检查（所有平台）

```bash
cmake --preset linux          # 或 windows / macos
cmake --build --preset linux
ctest --preset linux
```

| 检查 | 覆盖 |
|---|---|
| `ArchitectureChecks` | 快照与租约、失败清理、deadline 与取消、回调生命周期、`SharedMutex`、协议编解码，以及后端工厂选中的平台名 |
| `Cxx11Compliance`（仅 Windows） | 自研源码保持在 C++11 语言级；MSVC 2019 无 `/std:c++11`，该扫描是真正的门禁 |
| `CAbiChecks` / `PublicRoutingChecks` | 公开 C API 链接与路由契约 |

## Linux

```bash
cmake --preset linux
cmake --build --preset linux
ctest --preset linux
```

`LinuxSupportChecks` 覆盖自研 BlueZ 支撑层的纯逻辑；`NativeBackendSmoke` 在无蓝牙硬件的机器上验证后端可初始化且适配器数量为 0。真机复测时开启 `ORBBLE_TRACE=1`，观察 `cached_state=1, elapsed_ms=...` 与 `A001/A002 write/read complete/failed`。

## Windows

```powershell
cmake --preset windows
cmake --build --preset windows
ctest --preset windows
```

`NativeBackendSmoke` / `WindowsSupportChecks` 覆盖地址与 GUID 转换、HRESULT 映射、无无线电时的可用性上报；`NativeBackendGatt` 是需要真实设备地址的手工工具，不作为测试。

MSVC + Ninja 构建统一以 UTF-8 输出编译器信息，并探测实际 `/showIncludes` 前缀。若出现 `#deps 0` 或新旧头文件混用，重新配置后完整重编一次：

```powershell
cmake --preset windows
cmake --build --preset windows --clean-first
```

## Android / Apple

`ORBBLE_BACKEND=native` 且目标平台为 Android / Apple 时，会分别加入 `checks/android`、`checks/apple` 的离线检查。