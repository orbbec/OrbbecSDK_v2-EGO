# Linux 原生后端（P4-L）

## 实现状态

已按自研方案完成 Linux 原生后端，替代 vendor 的 BlueZ 路径：

- `LinuxBackend`：枚举 BlueZ 适配器，读取电源状态，扫描结果基于 D-Bus `GetManagedObjects` + `InterfacesAdded` + `PropertiesChanged`。
- `LinuxPeripheral`：BlueZ `Device1.Connect/Disconnect` 建立控制链路，LE ATT socket 负责数据面。
- `AttChannel`：自研 ATT PDU 编解码，支持服务/特征发现、读、写请求/命令、通知/指示订阅与 MTU 读取。
- `BluezBus` / `BluezMessages`：仅使用 `libdbus-1`，无 vendor 头或库依赖。
- `LinuxSupport`：地址、UUID、属性位、D-Bus/errno 到统一错误码的映射。

## 编译与依赖

- 语言级别：默认 C++11；构建传 `-DOMNIBLE_CXX_STANDARD=17` 可切换到 C++17。
- 依赖：`libdbus-1`、Linux Bluetooth 头（`bluetooth/l2cap.h` 等）、pthreads。
- CMake：`-DOMNIBLE_BACKEND=native`，CMake 自动选择 `src/platform/linux`。

## 已验证项

- Windows 主机对全部 Linux `.cpp` 做 MSVC `/std:c++14 /Zs` 语法检查通过（`AttChannel.cpp` 因本机缺少 POSIX socket 头只能完整编译于 Linux）。

## 真机验证缺口

本机无 WSL/Linux 环境，以下项必须在真实 Linux 机器上执行：

1. `cmake -DOMNIBLE_BACKEND=native` 完整编译与链接。
2. 真实 BlueZ 适配器扫描、连接、服务发现、读/写、通知、MTU 回归。
3. 与原 vendor BlueZ 路径的行为对齐测试（停扫等待、旧连接清理、随机地址）。
