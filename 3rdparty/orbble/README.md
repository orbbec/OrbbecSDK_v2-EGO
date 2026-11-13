# OrbBle

跨平台 BLE 库，公开 C / ObjC / Kotlin API，默认使用自研 native 后端。

```text
include/OrbBle/       公开 C / ObjC 头文件
src/bindings/            Apple 包装、Android 公开 JNI 包装
src/bindings/c/          公开 C API 实现
src/protocol/            协议编解码（独立目标）
src/session/             会话、扫描快照、跨会话设备租约、操作期限
src/diagnostics/         平台日志与配网诊断输出
src/platform/            orb::ble 接口、工厂与各平台自研后端
  windows/               WinRT 后端位置
  linux/                 BlueZ D-Bus / ATT 后端位置
  android/               BluetoothGatt / JNI 后端位置
  apple/                 CoreBluetooth 后端位置
src/fallback/            平台兜底
android-aar/             公开 Kotlin API 与 AAR 构建
checks/                  架构检查、C 消费者、离线回归
scripts/                 构建、发布打包、iOS 合并脚本
cmake/                   选项与编译设置
```

通用设备操作链：`C / ObjC / Kotlin → src/bindings/c 公开 API → 平台接口 → 自研后端（Windows / Linux / Android / Apple）`。扫描、连接、服务枚举、MTU、读写及通知经由该链路完成；快照刷新、设备租约与批量配网由业务状态机处理。详见 [架构与接口契约](docs/项目架构.md)。

Windows 需要 Visual Studio 2019 C++ 工作负载、Windows SDK 和 CMake ≥ 3.21：

```powershell
cmake --preset windows
cmake --build --preset windows
ctest --preset windows
```

Linux 需要 BlueZ / D-Bus 开发环境（例如 `libdbus-1-dev`、`libbluetooth-dev`）：

```bash
cmake --preset linux
cmake --build --preset linux
ctest --preset linux
```

需要 C++17 时使用 `linux-cpp17` 预设，或给构建脚本加 `--cxx17`：

```bash
./scripts/build_linux.sh --cxx17            # 构建目录 build/linux-native-cpp17
./scripts/build_linux.sh --cxx17 build/linux-cpp17 Release
```

macOS 使用 `macos` 预设，iOS 在 macOS 执行 `bash scripts/package_release_ios.sh`，Android 使用 `scripts/build_android.ps1` 或 [AAR 构建说明](android-aar/README.md)。真机扫描、连接和配网需另行回归。

生产发布链在 `scripts/`：`make_release.ps1 -Platform <windows|linux|android>` 一键产出 `release\OrbBle-<platform>-<版本>\` 与 zip（Windows 需先 `build_windows.ps1`，Android 加 `-Offline` 等参数走 `build_android.ps1 -BuildAar`；Linux/iOS/macOS 各有对应 `make_release_*.sh`）。

预设与构建脚本默认使用 Release（`scripts/build_windows.ps1 -Config Debug`、`scripts/build_linux.sh build/linux Debug` 可切回 Debug）。构建目录统一为 `build/<平台>`：Windows `build\windows`、Linux `build/linux`、macOS `build/macos`、iOS `build/ios-<sdk>`、Android `build/android-<abi>`。

| 构建选项 | 默认 | 用途 |
|---|---|---|
| `ORBBLE_BUILD_PUBLIC_API` | `ON` | 公开 C / ObjC / JNI 库 |
| `ORBBLE_BUILD_CHECKS` | `ON` | 架构与 C 消费者检查 |
| `ORBBLE_BUILD_DEMO` | `ON` | 扫描/连接与批量配网示例（Android AAR 构建显式关闭） |
| `ORBBLE_BACKEND` | `native` | 后端选择（`native` / `none`） |
| `ORBBLE_CXX_STANDARD` | `11` | 自研代码语言标准（`11`/`14`/`17`），所有平台统一生效 |

动态库名为 `OrbBle`，Android 另含 `OrbBleJni`。`cmake --install <build-dir> --config Release --prefix <dir>` 安装公开头文件与库。iOS 静态发布需合并主库与 session / protocol / platform 静态依赖，脚本已包含这一过程。
