# OmniBle

OmniBle 是 SDK 内置的 BLE 配网库。公开 C ABI 位于 SDK 根目录下的 `include/libobsensor/h/OmniBle.h`，C++11 封装位于 `include/libobsensor/hpp/OmniBle.hpp`；Windows、Linux、Android 和 Apple 平台分别使用对应的原生 BLE 后端。

SDK 默认构建 OmniBle。无需 BLE 配网时，可在配置 SDK 时设置 `-DOB_BUILD_OMNIBLE=OFF`。启用 `-DOB_BUILD_TESTS=ON` 后，SDK CTest 会运行 `ob_omnible_c_abi` 和 `ob_omnible_cpp_api` 检查。

C 程序包含 `<libobsensor/h/OmniBle.h>`；C++11 程序包含 `<libobsensor/hpp/OmniBle.hpp>`，使用 `ob::ble::Session` 和 `ob::ble::ScanSnapshot`。两种接口都需要链接 `OmniBle` 库，C++ 封装不会将蓝牙实现并入 OrbbecSDK。

| 目录 | 用途 |
| --- | --- |
| `../../include/libobsensor/h/OmniBle.h` | 公开 C API 头文件 |
| `../../include/libobsensor/hpp/OmniBle.hpp` | 基于 C ABI 的 C++11 封装 |
| `src/bindings/` | C API 实现和 Android 运行时 JNI 桥 |
| `src/protocol/` | BLE 配网协议编解码 |
| `src/session/` | 会话、扫描快照和操作期限 |
| `src/platform/` | 各平台原生 BLE 后端 |
| `src/diagnostics/` | 诊断日志实现 |
| `docs/protocol/` | 协议资料 |

默认后端是 `native`。Linux 构建需要 `libdbus-1` 开发文件和 Linux Bluetooth 头；Apple 构建需要 CoreBluetooth 和 Foundation。Android 后端还需要应用提供 Java 桥和初始化上下文，具体实现见 `src/bindings/android/bridge/`。

`OMNIBLE_CXX_STANDARD` 默认为 11，可设置为 17。`OMNIBLE_BACKEND=none` 只用于不构建公开 API 的核心库开发。
