# Android 原生后端（M5）

扩展三类内部 BLE 接口，自有 JNI 桥接 `android.bluetooth.le` / `BluetoothGatt`。当前未实现。

内部 Java 包固定为 `com.orb.orbble.bridge`，公开包装保留 `com.orb.orbble` 和 `OrbBle_Android_InitializeJavaVM`。公开 JNI 实现归属 `src/bindings/android/`。Gradle 从根 CMake 构建 `OrbBle` / `OrbBleJni` 双库，并从过渡源码生成 Java 输入。后续替换串行 GATT、CCCD、超时/取消、attach/detach、全局引用与断连清理，保留公开包名和双库加载约定。
