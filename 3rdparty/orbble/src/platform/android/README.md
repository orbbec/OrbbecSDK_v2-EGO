# Android 原生后端（P5-A）

## 实现状态

已按自研方案完成 Android 原生后端，替代 vendor 的 `orbdroidbridge` 路径：

- `AndroidBackend` / `AndroidPeripheral`：实现 `IBleBackend` / `IBleAdapter` / `IBlePeripheral` 三类内部接口。
- `AndroidSupport`：UUID、MAC 地址、GATT 状态、服务发现 payload 的纯 C++ 解析。
- `OrbBleAndroidBridge`：JNI 桥，管理 Java `OrbBleBridge` 单例、请求 token、扫描结果、GATT 回调与通知分发。
- `bridge/OrbBleBridge.java`：自研 Java BLE 封装，直接使用 `android.bluetooth.le` 和 `BluetoothGatt`。
- `OrbBleJni.cpp`：新增 `nativeInitializeBridge(context)`，由 Kotlin 包装器传入 Application Context 后注册 JNI 桥。

## 编译与依赖

- 语言级别：默认 C++11；构建传 `-DORBBLE_CXX_STANDARD=17` 可切换到 C++17（`OrbBleJni.cpp` 公开 JNI 目标仍为 17）。
- 依赖：Android SDK / NDK、JNI、`android.bluetooth.le`、`BluetoothGatt`。
- CMake：`-DORBBLE_BACKEND=native`，CMake 自动选择 `src/platform/android`。
- Gradle：`android-aar/orbble/build.gradle.kts` 现在从 `src/bindings/android/bridge` 同步自研 Java 桥。

## 已验证项

- `checks/cxx11_compliance.ps1` 通过。
- NDK r27 clang `aarch64-linux-android24` 对 `AndroidBackend.cpp` 和 `OrbBleAndroidBridge.cpp` 语法检查通过。
- MSVC 对 `AndroidSupport.cpp` / `AndroidSupportChecks.cpp` 语法检查通过。
- Windows native 构建 `build/p3w` 与 `ctest` 6/6 通过，确认无跨平台回归。

## 真机验证缺口

本机无法运行 Android Gradle 构建或真机测试，以下项必须补齐：

1. `scripts/build_android.ps1` 全量 Android AAR / APK 构建。
2. `OrbBleClient(context)` 初始化链路验证。
3. 真实设备扫描、连接、服务发现、读/写、通知、MTU 回归。
4. 多设备并发场景下请求 token 回传与断连清理验证。
