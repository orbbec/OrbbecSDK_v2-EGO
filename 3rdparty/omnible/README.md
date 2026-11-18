# OmniBle

OmniBle 是 SDK 内置的 BLE 配网库。公开接口只有 `include/OmniBle/omnible.h` 中的 C ABI；Windows、Linux、Android 和 Apple 平台分别使用对应的原生 BLE 后端。

SDK 默认构建 OmniBle。无需 BLE 配网时，可在配置 SDK 时设置 `-DOB_BUILD_OMNIBLE=OFF`。启用 `-DOB_BUILD_TESTS=ON` 后，SDK CTest 会运行 `ob_omnible_c_abi` 检查。

| 目录 | 用途 |
| --- | --- |
| `include/OmniBle/` | 公开 C API 头文件 |
| `src/bindings/` | C API 实现和 Android 运行时 JNI 桥 |
| `src/protocol/` | BLE 配网协议编解码 |
| `src/session/` | 会话、扫描快照和操作期限 |
| `src/platform/` | 各平台原生 BLE 后端 |
| `src/diagnostics/` | 诊断日志实现 |
| `docs/protocol/` | 协议资料 |

默认后端是 `native`。Linux 构建需要 `libdbus-1` 开发文件和 Linux Bluetooth 头；Apple 构建需要 CoreBluetooth 和 Foundation。Android 后端还需要应用提供 Java 桥和初始化上下文，具体实现见 `src/bindings/android/bridge/`。

`OMNIBLE_CXX_STANDARD` 默认为 11，可设置为 17。`OMNIBLE_BACKEND=none` 只用于不构建公开 API 的核心库开发。
