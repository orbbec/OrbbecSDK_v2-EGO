# Android 原生后端（P5-A）

## 实现状态

已按自研方案完成 Android 原生后端，替代 vendor 的 `orbdroidbridge` 路径：

- `AndroidBackend` / `AndroidPeripheral`：实现 `IBleBackend` / `IBleAdapter` / `IBlePeripheral` 三类内部接口。
- `AndroidSupport`：UUID、MAC 地址、GATT 状态、服务发现 payload 的纯 C++ 解析。
- `OmniBleAndroidBridge`：JNI 桥，管理 Java `OmniBleBridge` 单例、请求 token、扫描结果、GATT 回调与通知分发。
- `obsensor_jni/src/main/java/com/orbbec/obsensor/omnible/OmniBleBridge.java`：自研 Java BLE 封装，直接使用 `android.bluetooth.le` 和 `BluetoothGatt`，随 obsensor AAR 打包。
- `obsensor_jni/src/main/cpp/omnible/OmniBleJni.cpp`：提供 `nativeInitializeBridge(context)`，由 Android 宿主传入 Application Context 后注册 JNI 桥。

## 编译与依赖

- 语言级别：默认 C++11；构建传 `-DOMNIBLE_CXX_STANDARD=17` 可切换到 C++17。
- 依赖：Android SDK / NDK、JNI、`android.bluetooth.le`、`BluetoothGatt`。
- CMake：`-DOMNIBLE_BACKEND=native`，CMake 自动选择 `src/platform/android`。
- Java 桥源码位于 `src/bindings/android/bridge/`，Android 宿主需要将其纳入应用构建。

## 已验证项

- NDK r27 clang `aarch64-linux-android24` 对 `AndroidBackend.cpp` 和 `OmniBleAndroidBridge.cpp` 语法检查通过。

## 真机验证缺口

本机无法运行 Android Gradle 构建或真机测试，以下项必须补齐：

1. SDK Android 构建及 Java 桥初始化链路验证。
2. Android 宿主初始化上下文的链路验证。
3. 真实设备扫描、连接、服务发现、读/写、通知、MTU 回归。
4. 多设备并发场景下请求 token 回传与断连清理验证。
