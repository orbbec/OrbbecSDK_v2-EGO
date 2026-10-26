# OrbBle 安卓蓝牙库使用说明

本文面向 `OrbBle-android-1.1.9` 发布包，说明 Android 应用如何集成发布包中的 `OrbBle-1.1.9.aar`，以及如何通过 AAR 内置的 `OrbBleClient` 高层封装或 `OrbBleNative` JNI 接口完成 BLE 扫描、连接、GATT 读写、Wi-Fi 列表扫描、Wi-Fi 配网、IP 查询、腕部蓝牙名称同步和资源释放。

注意：`OrbBle-android-1.1.9` 的 AAR 已包含 `OrbBleClient`、`OrbBlePermissions`、`OrbBleScanResult`、`OrbBleOperationResult` 等 Kotlin 封装，并通过 `OrbBleClient.syncWristBluetoothNames()` 暴露腕部蓝牙同步接口。

## 1. 库能力概览

`OrbBle-android-1.1.9` 的 Kotlin/JNI 层提供以下能力：

- 扫描附近带有蓝牙名称的 BLE 设备。
- 实时扫描（回调式，设备出现或更新时即时回调）。
- 获取设备名称、地址、RSSI 和是否可连接。
- 按设备名称或设备地址连接 BLE 外设。
- 断开当前 BLE 连接。
- 获取连接后的 MTU。
- 读取 characteristic。
- 使用 ATT Write Request 或 ATT Write Command 写入 characteristic。
- 使用固定 FFE0/FF03 通道发送 Wi-Fi 配网命令。
- 使用固定 FFE0/FF03 通道查询设备 IP。
- 使用固定 FF03 写 + FF07 Notify 通道扫描设备侧 Wi-Fi 列表。
- 多设备批量配网（扫描快照 + 并发下发 Wi-Fi 配置并轮询 IP）。
- 使用固定 FFE0/FF06 通道同步腕部蓝牙名称列表。
- 读取 native session 的最近一次错误文本。
- 使用 `OrbBleClient` 统一封装 handle 生命周期、错误文本和常见返回结构。
- 使用 `OrbBlePermissions` 处理 Android 12+ 蓝牙权限和 Android 11 及以下定位权限。

1.1.9 的 AAR Kotlin/JNI 层没有直接暴露以下 C API 能力：

- characteristic 枚举。
- 连接状态查询。
- notification / indication 等待。
- 通用协议通道配置和通用协议收发。

如业务需要这些能力，需要基于发布包中的 `include/OrbBle/orbble.h` 自行扩展 JNI。

## 2. 发布包和 AAR 内容

发布包目录：

```text
release/OrbBle-android-1.1.9/
```

主要内容：

```text
aar/OrbBle-1.1.9.aar
include/OrbBle/orbble.h
docs/ANDROID_GUIDE.md
examples/android-jni/
meta/VERSION.txt
```

`OrbBle-1.1.9.aar` 已包含：

```text
libOrbBle.so
libOrbBleJni.so
com.orb.orbble.OrbBleNative
com.orb.orbble.OrbBleClient
com.orb.orbble.OrbBlePermissions
com.orb.orbble.OrbBlePermissionState
com.orb.orbble.OrbBleScanDevice
com.orb.orbble.OrbBleScanCallback
com.orb.orbble.OrbBleScanEventType
com.orb.orbble.OrbBleNativeScanCallback
com.orb.orbble.OrbBleScanResult
com.orb.orbble.OrbBleOperationResult
com.orb.orbble.OrbBleReadResult
com.orb.orbble.OrbBleMtuResult
com.orb.orbble.OrbBleWifiConfigResponse
com.orb.orbble.OrbBleWifiConfigResult
com.orb.orbble.OrbBleWifiScanResult
com.orb.orbble.OrbBleWifiScanResponse
com.orb.orbble.OrbBleIpResponse
com.orb.orbble.OrbBleIpResult
com.orb.orbble.bridge.*
```

运行基线：

```text
minSdk:      24
Android ABI: arm64-v8a, armeabi-v7a
```

建议应用工程使用：

```text
compileSdk: 31 或更高，推荐 36
Java/Kotlin target: 17
```

注意：

- AAR 不包含 `x86` 和 `x86_64` 原生库，常规 x86 Android 模拟器会触发 `UnsatisfiedLinkError`。
- 联调建议使用 ARM 真机，或使用能够运行 ARM ABI 的环境。
- 发布包中的 `examples/android-jni/` 是 JNI 参考源码，不会被打进 AAR。
- AAR 内置 `consumer-rules.pro` 已包含公开 Kotlin 封装、Android BLE bridge 和 native 方法的 keep 规则；如果应用侧还有二次裁剪或重打包，仍建议按第 4 节复核。

## 3. 集成 AAR

将发布包中的 AAR 放入应用模块：

```text
app/libs/OrbBle-1.1.9.aar
```

在应用模块的 `build.gradle.kts` 中添加依赖：

```kotlin
dependencies {
    implementation(files("libs/OrbBle-1.1.9.aar"))
}
```

建议的 Android 配置：

```kotlin
android {
    compileSdk = 36

    defaultConfig {
        minSdk = 24
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }
}
```

如果应用限制 ABI，至少保留 AAR 实际提供的一个 ABI：

```kotlin
android {
    defaultConfig {
        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a")
        }
    }
}
```

## 4. 混淆和压缩

1.1.9 AAR 内置的 `consumer-rules.pro` 已随 AAR 传递给应用工程。若应用开启 `minifyEnabled = true`，或对 AAR 做二次裁剪、重打包，建议确认最终规则至少包含：

```proguard
-keep class com.orb.orbble.** { *; }
-keep class com.orb.orbble.bridge.** { *; }
-keepclasseswithmembernames class * {
    native <methods>;
}
```

如果应用重新打包或裁剪了 AAR 内容，应确认 APK/AAB 中仍同时包含：

```text
libOrbBle.so
libOrbBleJni.so
com.orb.orbble.*
com.orb.orbble.bridge.*
```

## 5. Android 权限和系统开关

1.1.9 AAR manifest 实际声明：

```xml
<uses-feature
    android:name="android.hardware.bluetooth_le"
    android:required="false" />

<uses-permission
    android:name="android.permission.BLUETOOTH"
    android:maxSdkVersion="30" />
<uses-permission
    android:name="android.permission.BLUETOOTH_ADMIN"
    android:maxSdkVersion="30" />
<uses-permission
    android:name="android.permission.ACCESS_FINE_LOCATION"
    android:maxSdkVersion="30" />
<uses-permission android:name="android.permission.BLUETOOTH_CONNECT" />
<uses-permission
    android:name="android.permission.BLUETOOTH_SCAN"
    android:usesPermissionFlags="neverForLocation" />
```

如果应用自己的 manifest 覆盖或收敛权限，请保留 Android 11 及以下 BLE 扫描所需的 `ACCESS_FINE_LOCATION`：

```xml
<uses-permission
    android:name="android.permission.ACCESS_FINE_LOCATION"
    android:maxSdkVersion="30" />
```

运行时权限规则：

```text
Android 12 及以上:
  请求 BLUETOOTH_SCAN
  请求 BLUETOOTH_CONNECT

Android 11 及以下:
  请求 ACCESS_FINE_LOCATION
  确认系统定位服务已开启
```

1.1.9 提供 `OrbBlePermissions` helper，推荐在扫描前统一判断权限和定位服务状态：

```kotlin
val permissionState = OrbBlePermissions.evaluateScanAvailability(context)
if (!permissionState.canScan) {
    OrbBlePermissions.requestPermissions(activity, REQUEST_BLE_PERMISSIONS)
    // Android 11 及以下还需要确认系统定位服务已开启。
}
```

扫描前还应检查 BLE feature：

```kotlin
val hasBle = packageManager.hasSystemFeature(
    android.content.pm.PackageManager.FEATURE_BLUETOOTH_LE
)
```

扫描前还应检查系统蓝牙是否已开启。不要静默启用蓝牙，应通过系统界面让用户开启。

`BLUETOOTH_SCAN` 在 AAR 中带有 `neverForLocation`。如果应用确实使用 BLE 推导物理位置，或目标广播受该标记影响，应由应用侧根据 Android 权限政策覆盖 manifest 声明并申请相应位置权限。

## 6. 线程模型和生命周期

`OrbBleClient` 和 `OrbBleNative` 的 BLE 方法都是同步阻塞调用，不应在主线程执行。建议使用 `Dispatchers.IO`、单线程 `ExecutorService` 或应用已有的后台任务框架。

同一个 native handle 建议只由一个串行任务使用。底层 C API 会在 session 内部串行化调用，但并发业务流程仍可能互相等待，并且可能改变连接状态。

标准生命周期：

```text
nativeCreate()
  -> scan/connect/read/write/configureWifi/requestIp
  -> nativeDisconnect()
  -> nativeDestroy()
```

`nativeCreate()` 返回 `0L` 表示创建 session 失败。所有后续调用都必须使用有效 handle。业务结束时必须调用 `nativeDestroy()`，不要依赖 GC 释放 native 资源。

如果使用 `OrbBleClient`，推荐用 `use { ... }` 或在组件生命周期结束时调用 `close()`；单次业务完成后仍建议显式调用 `disconnect()` 释放 BLE 连接。

普通 AAR 使用方不需要手动调用 `OrbBle_Android_InitializeJavaVM()`。AAR 内的 `libOrbBleJni.so` 会在 `JNI_OnLoad()` 中完成 Android JVM 初始化。

## 7. OrbBleNative API

1.1.9 AAR 暴露的 Kotlin 对象：

```kotlin
object OrbBleNative {
    const val STATUS_OK = 0
    const val STATUS_INVALID_ARGUMENT = 1
    const val STATUS_ADAPTER_NOT_FOUND = 2
    const val STATUS_DEVICE_NOT_FOUND = 3
    const val STATUS_NOT_CONNECTED = 4
    const val STATUS_BUFFER_TOO_SMALL = 5
    const val STATUS_BLUETOOTH_UNAVAILABLE = 6
    const val STATUS_OPERATION_FAILED = 7
    const val STATUS_TIMEOUT = 8
    const val STATUS_PROTOCOL_ERROR = 9
    const val STATUS_REMOTE_ERROR = 10
    const val STATUS_NOT_CONFIGURED = 11

    const val IP_RESULT_SUCCESS = 0
    const val IP_RESULT_NOT_CONFIGURED = 1
    const val IP_RESULT_CONFIGURING = 2
    const val IP_RESULT_CONFIGURE_FAILED = 3

    const val SCAN_EVENT_FOUND = 0
    const val SCAN_EVENT_UPDATED = 1

    external fun nativeInitialize(): Int
    external fun nativeCreate(): Long
    external fun nativeDestroy(nativeHandle: Long)
    external fun nativeScanDevices(nativeHandle: Long, timeoutMs: Int): Array<OrbBleScanDevice>?
    external fun nativeScanDevicesRealtime(
        nativeHandle: Long,
        timeoutMs: Int,
        callback: OrbBleNativeScanCallback
    ): Array<OrbBleScanDevice>?
    external fun nativeConnectByName(nativeHandle: Long, deviceName: String, timeoutMs: Int): Int
    external fun nativeConnectByAddress(nativeHandle: Long, deviceAddress: String, timeoutMs: Int): Int
    external fun nativeDisconnect(nativeHandle: Long): Int
    external fun nativeGetMtu(nativeHandle: Long): Int
    external fun nativeRead(nativeHandle: Long, serviceUuid: String, characteristicUuid: String): ByteArray?
    external fun nativeWriteRequest(nativeHandle: Long, serviceUuid: String, characteristicUuid: String, payload: ByteArray): Int
    external fun nativeWriteCommand(nativeHandle: Long, serviceUuid: String, characteristicUuid: String, payload: ByteArray): Int
    external fun nativeConfigureWifi(nativeHandle: Long, ssid: String, password: String, timeoutMs: Int): OrbBleWifiConfigResponse?
    external fun nativeScanWifi(
        nativeHandle: Long,
        ssidPrefix: String?,
        scanTimeSeconds: Int,
        fragmentSize: Int,
        timeoutMs: Int
    ): OrbBleWifiScanResponse?
    external fun nativeRequestIp(nativeHandle: Long, timeoutMs: Int): OrbBleIpResponse?
    external fun nativeSyncWristBluetoothNames(nativeHandle: Long, deviceNames: Array<String>): Int
    external fun nativeGetLastError(nativeHandle: Long): String

    fun statusName(status: Int): String
}
```

`nativeInitialize()` 在 `OrbBleNative` 的 `init` 块中自动调用（同时加载 `libOrbBle.so` 和 `libOrbBleJni.so`），应用不要重复调用。

数据类：

```kotlin
data class OrbBleScanDevice(
    val deviceName: String,
    val deviceAddress: String,
    val rssi: Int,
    val isConnectable: Boolean
)

data class OrbBleWifiConfigResponse(
    val result: Int,
    val reason: String
)

data class OrbBleWifiScanResult(
    val ssid: String
)

data class OrbBleWifiScanResponse(
    val status: Int,
    val results: List<OrbBleWifiScanResult>,
    val deviceStatusCode: Int,
    val errorMessage: String
)

data class OrbBleIpResponse(
    val result: Int,
    val ip: String,
    val reason: String
)

fun interface OrbBleNativeScanCallback {
    fun onScanResult(device: OrbBleScanDevice, eventType: Int)
}

fun interface OrbBleScanCallback {
    fun onScanResult(device: OrbBleScanDevice, eventType: OrbBleScanEventType)
}

enum class OrbBleScanEventType(val nativeValue: Int) {
    FOUND(OrbBleNative.SCAN_EVENT_FOUND),
    UPDATED(OrbBleNative.SCAN_EVENT_UPDATED)
}
```

回调类型说明：`OrbBleNative.nativeScanDevicesRealtime()` 使用 `OrbBleNativeScanCallback`，其 `eventType` 为 Int 原生值（`SCAN_EVENT_FOUND` / `SCAN_EVENT_UPDATED`）；`OrbBleClient.scanDevicesRealtime()` 使用 `OrbBleScanCallback`，其 `eventType` 为枚举 `OrbBleScanEventType`（`FOUND` / `UPDATED`）。

### OrbBleClient 高层封装

业务代码优先使用 `OrbBleClient`，只有需要自定义 JNI、扩展 C API 或精细管理 native handle 时才直接调用 `OrbBleNative`。

```kotlin
OrbBleClient().use { client ->
    val scan = client.scanDevices(timeoutMs = 5000)
    val connect = client.connectByAddress(deviceAddress, timeoutMs = 5000)
    val mtu = client.getMtu()
    val wifiScan = client.scanWifi(ssidPrefix = "Office")
    val wifi = client.configureWifi(ssid, password, timeoutMs = 15000)
    val ip = client.requestIp(timeoutMs = 1000)
    client.disconnect()
}
```

## 8. 状态码和错误文本

Kotlin 层和 C 头文件保持一致，当前声明了 `0..11` 的状态常量：

```text
STATUS_TIMEOUT        = 8
STATUS_PROTOCOL_ERROR = 9
STATUS_REMOTE_ERROR   = 10
STATUS_NOT_CONFIGURED = 11
```

JNI 方法返回的是底层 C API 的整数状态。业务代码应优先使用 `OrbBleNative.statusName(status)` 转换日志文本，同时保留对未知状态值的兜底处理。

状态文本转换：

```kotlin
val statusText = OrbBleNative.statusName(status)
```

错误文本读取规则：

- `nativeConnectByName()`、`nativeConnectByAddress()`、`nativeDisconnect()`、`nativeWriteRequest()`、`nativeWriteCommand()` 返回非 0 状态时，立即调用 `nativeGetLastError(handle)`。
- `nativeScanDevices()` 返回 `null` 表示失败，立即调用 `nativeGetLastError(handle)`。
- `nativeGetMtu()` 返回 `-1` 表示失败，立即调用 `nativeGetLastError(handle)`。
- `nativeRead()` 返回 `null` 表示失败，返回空 `ByteArray` 表示读成功但数据为空。
- `nativeConfigureWifi()` 和 `nativeRequestIp()` 返回 `null` 表示 BLE 传输、协议解析或超时失败，立即调用 `nativeGetLastError(handle)`。
- `nativeScanWifi()` 返回对象中的 `status` 是 Wi-Fi 列表扫描的 C API 状态；失败时读取 `errorMessage`，设备端拒绝请求时同时读取 `deviceStatusCode`。
- 后续调用可能覆盖错误文本，失败后应立即读取。

## 9. 扫描 BLE 设备

接口：

```kotlin
val devices: Array<OrbBleScanDevice>? =
    OrbBleNative.nativeScanDevices(handle, timeoutMs)
```

`timeoutMs <= 0` 时，底层使用默认扫描时间 `5000ms`。

扫描过滤规则：

- 扫描入口不再依赖名称前缀或 Service UUID 预过滤。
- 库在公共层统一过滤空名称广播设备（全平台行为一致），最终返回列表只保留蓝牙名称非空的设备。
- 如需查看全部设备（包括空名称设备），可在应用启动早期调用 `android.system.Os.setenv("ORBBLE_ALLOW_UNNAMED_SCAN_RESULTS", "1", true)` 关闭过滤。

扫描示例：

```kotlin
val devices = OrbBleNative.nativeScanDevices(handle, 5000)
if (devices == null) {
    val error = OrbBleNative.nativeGetLastError(handle)
    error("BLE scan failed: $error")
}

val candidates = devices
    .filter { it.isConnectable }
    .sortedByDescending { it.rssi }
```

实时扫描示例：

```kotlin
val finalScan = client.scanDevicesRealtime(timeoutMs = 5000) { device, eventType ->
    Log.d("OrbBle", "scan event=$eventType device=$device")
}
```

注意：

- 空数组表示扫描成功但没有找到带有蓝牙名称的设备。
- 地址应优先来自刚完成的扫描结果，不建议长期持久化未经验证的 Android BLE 地址。
- 扫描为空时优先检查权限、定位服务、蓝牙开关、广播内容和 `neverForLocation` 影响。
- `scanDevicesRealtime()` 的回调仍然可能在底层扫描线程触发，因此不要在回调里再次操作同一个 `client` 或底层 `handle`。
- 回调里不要再次调用扫描、连接、读写、断开或 `nativeGetLastError()`；如需继续 BLE 操作，请等实时扫描接口返回后再执行。

## 10. 连接和断开

按地址连接：

```kotlin
val status = OrbBleNative.nativeConnectByAddress(
    handle,
    selected.deviceAddress,
    5000
)
if (status != OrbBleNative.STATUS_OK) {
    val error = OrbBleNative.nativeGetLastError(handle)
    error("connect failed: ${OrbBleNative.statusName(status)} $error")
}
```

按名称连接：

```kotlin
val status = OrbBleNative.nativeConnectByName(
    handle,
    "Orb-Device",
    5000
)
```

连接规则：

- 连接接口会扫描并选择匹配条件下 RSSI 最强的可连接设备。
- `timeoutMs` 是查找目标设备时使用的扫描时间，不是严格的底层 GATT 连接总超时。
- 同一 session 会缓存最近一次非空扫描结果约 30 秒，连接时会优先复用该缓存。
- 同一 handle 上如果已有连接，连接新设备前会先断开旧连接。

断开连接：

```kotlin
val status = OrbBleNative.nativeDisconnect(handle)
if (status != OrbBleNative.STATUS_OK) {
    val error = OrbBleNative.nativeGetLastError(handle)
    error("disconnect failed: ${OrbBleNative.statusName(status)} $error")
}
```

## 11. 获取 MTU

接口：

```kotlin
val mtu = OrbBleNative.nativeGetMtu(handle)
if (mtu <= 0) {
    val error = OrbBleNative.nativeGetLastError(handle)
    error("get MTU failed: $error")
}
```

建议在连接成功后调用 `nativeGetMtu()` 验证 GATT 链路可用。

## 12. GATT 读写

读取 characteristic：

```kotlin
val data = OrbBleNative.nativeRead(
    handle,
    "0000ffe0-0000-1000-8000-00805f9b34fb",
    "0000ff03-0000-1000-8000-00805f9b34fb"
)
if (data == null) {
    val error = OrbBleNative.nativeGetLastError(handle)
    error("read failed: $error")
}
```

使用 Write Request 写入：

```kotlin
val status = OrbBleNative.nativeWriteRequest(
    handle,
    serviceUuid,
    characteristicUuid,
    payload
)
```

使用 Write Command 写入：

```kotlin
val status = OrbBleNative.nativeWriteCommand(
    handle,
    serviceUuid,
    characteristicUuid,
    payload
)
```

写入失败处理：

```kotlin
if (status != OrbBleNative.STATUS_OK) {
    val error = OrbBleNative.nativeGetLastError(handle)
    error("write failed: ${OrbBleNative.statusName(status)} $error")
}
```

UUID 应使用完整规范格式。写入长度受协商 MTU 和目标 characteristic 属性限制。

## 13. Wi-Fi 配网

接口：

```kotlin
val response = OrbBleNative.nativeConfigureWifi(
    handle,
    ssid,
    password,
    10000
)
```

失败处理：

```kotlin
if (response == null) {
    val error = OrbBleNative.nativeGetLastError(handle)
    error("configure Wi-Fi transport failed: $error")
}

if (response.result != 0) {
    error("device Wi-Fi configure failed: ${response.reason}")
}
```

固定通道：

```text
service UUID:        0000ffe0-0000-1000-8000-00805f9b34fb
characteristic UUID: 0000ff03-0000-1000-8000-00805f9b34fb
```

请求和响应的完整字节布局见 `docs/protocol/BLE设备通信协议设计文档.md`。请求携带固定长度的 SSID 字段和 password 字段；响应包含一个 ASCII 结果字符和固定长度的原因文本。

其中 `result` 字段必须是 ASCII 字符：

```text
'0' 表示成功
'1' 表示失败
```

JNI 返回给 Kotlin 后，`response.result` 会被转换为整数 `0` 或 `1`。设备端不要把该字段实现为二进制 `0x00` 或 `0x01`。

限制和建议：

- SSID 不能为空。
- SSID 最大 32 字节。
- password 最大 32 字节，空字符串可用于开放网络。
- 字段长度按编码后的字节数计算，不按 Kotlin 字符数计算。
- 为避免设备端编码差异，优先使用设备协议明确支持的 ASCII 或 UTF-8 内容。
- 日志中不要输出明文 Wi-Fi 密码。
- 配网响应成功只表示设备接受并处理了配网请求，不等于设备已经获取 IP。

## 14. 查询设备 IP

接口：

```kotlin
val response = OrbBleNative.nativeRequestIp(handle, 10000)
```

失败处理：

```kotlin
if (response == null) {
    val error = OrbBleNative.nativeGetLastError(handle)
    error("request IP transport failed: $error")
}
```

设备结果码：

```text
IP_RESULT_SUCCESS          = 0
IP_RESULT_NOT_CONFIGURED   = 1
IP_RESULT_CONFIGURING      = 2
IP_RESULT_CONFIGURE_FAILED = 3
```

固定请求格式：请求无附加数据；响应包含一个 ASCII 结果字符、固定长度的 IP 或原因文本（完整字节布局见 `docs/protocol/BLE设备通信协议设计文档.md`）。

`result` 字段必须是 ASCII 字符：

```text
'0' success
'1' not configured
'2' configuring
'3' configure failed
```

JNI 返回给 Kotlin 后，`response.result` 会被转换为整数 `0..3`。设备端不要把该字段实现为二进制 `0x00..0x03`。

成功条件：

```kotlin
response.result == OrbBleNative.IP_RESULT_SUCCESS &&
    response.ip.isNotBlank()
```

轮询示例：

```kotlin
var deviceIp: String? = null

for (attempt in 1..30) {
    val response = OrbBleNative.nativeRequestIp(handle, 1000)
        ?: error("request IP failed: ${OrbBleNative.nativeGetLastError(handle)}")

    when (response.result) {
        OrbBleNative.IP_RESULT_SUCCESS -> {
            if (response.ip.isNotBlank()) {
                deviceIp = response.ip
                break
            }
        }
        OrbBleNative.IP_RESULT_NOT_CONFIGURED -> {
            error("device Wi-Fi is not configured: ${response.reason}")
        }
        OrbBleNative.IP_RESULT_CONFIGURING -> {
            // Continue polling.
        }
        OrbBleNative.IP_RESULT_CONFIGURE_FAILED -> {
            error("device Wi-Fi configure failed: ${response.reason}")
        }
        else -> {
            error("unknown IP result: ${response.result}, reason=${response.reason}")
        }
    }

    if (attempt < 30) {
        kotlinx.coroutines.delay(1000)
    }
}
```

## 15. 多设备并发配网

`OrbBleClient` 提供基于扫描快照的多设备批量配网。库内部会先执行一次扫描建立快照，再按地址并发连接设备、下发 Wi-Fi 配置并轮询设备 IP。

接口（参数均有默认值）：

```kotlin
val response = client.provisionWifiBatch(
    deviceAddresses = listOf("AA:BB:CC:DD:EE:F0", "AA:BB:CC:DD:EE:F1"),
    ssid = "MyWiFi",
    password = "MyPassword",
    scanTimeoutMs = 3000              // 默认 3000
)
```

需要逐步展示进度时，使用带回调的版本：

```kotlin
val response = client.provisionWifiBatchWithProgress(
    deviceAddresses, ssid, password
) { result ->
    // result.state / result.status / result.deviceName ...
    // 回调可能运行在 native BLE 工作线程，应快速返回，不要在其中操作 UI
}
```

返回结构：

```kotlin
data class OrbBleBatchProvisionResult(
    val deviceIndex: Int,
    val deviceName: String,
    val deviceAddress: String,
    val state: Int,
    val status: Int,
    val wifiResult: Int,
    val reason: String,
    val queueElapsedMs: Long,
    val connectElapsedMs: Long,
    val configureElapsedMs: Long,
    val ipElapsedMs: Long,
    val totalElapsedMs: Long,
    val ipResult: Int,
    val ipAddress: String
)

data class OrbBleBatchProvisionResponse(
    val status: Int,
    val results: List<OrbBleBatchProvisionResult>,
    val errorMessage: String
)
```

`state` 取值与 C API 的 `OrbBleBatchProvisionState` 一致：

```text
0 QUEUED          排队等待 worker 槽位
1 CONNECTING      正在建立连接
2 PROVISIONING    已连接，正在下发 Wi-Fi 配置
3 SUCCEEDED       配网并获取 IP 成功
4 FAILED          失败，原因见 status / reason
5 REQUESTING_IP   正在轮询设备 IP
```

行为说明：

- 该调用是阻塞调用，必须在后台线程或协程 IO 调度器中执行。
- `deviceAddresses` 不能重复，且必须能匹配快照中的可连接设备；地址无效或重复时整批失败并返回 `STATUS_DEVICE_NOT_FOUND` 或 `STATUS_INVALID_ARGUMENT`。
- `status == STATUS_OK` 表示所有选中设备都成功；部分设备失败时逐项检查 `results` 中的 `state`、`status`、`reason` 和 `ipAddress`。
- 并发数固定为 `min(设备数, 5)`，超出的设备自动排队，工作线程空闲后立即接续；连接失败按库内常量重试 3 次（不可配置）。
- 已配网设备在结束后会自动断开并清理连接；`ipResult` 与 `ipAddress` 仅在设备成功返回 IP 查询结果时有值。
- 批量配网失败排查可结合 `troubleshooting/MultiDeviceWifiConfig_Diagnostics.md` 中的关键日志说明。

使用示例：

```kotlin
OrbBleClient().use { client ->
    val scan = client.scanDevices(timeoutMs = 5000)
    check(scan.status == OrbBleNative.STATUS_OK) { "scan failed: ${scan.errorMessage}" }

    val addresses = scan.devices
        .filter { it.isConnectable && it.deviceName.startsWith("Orb-") }
        .map { it.deviceAddress }

    val response = client.provisionWifiBatch(addresses, ssid = "MyWiFi", password = "MyPassword")
    if (response.status == OrbBleNative.STATUS_OK) {
        response.results.forEach { Log.d("OrbBle", "${it.deviceName}: ${it.ipAddress}") }
    } else {
        Log.e("OrbBle", "batch failed: ${response.errorMessage}")
    }
}
```

## 16. Wi-Fi 列表扫描

Wi-Fi 列表扫描用于读取 BLE 外设自身扫描到的 Wi-Fi SSID 列表，不使用 Android 主机的 WLAN 扫描 API，也不需要额外的 WLAN 权限（BLE 权限要求见第 5 节）。

接口（`OrbBleClient`，参数均有默认值）：

```kotlin
val response = client.scanWifi(
    ssidPrefix = "Office",      // 可选，null 或空串表示不筛选
    scanTimeSeconds = 2,        // 有效范围 1..60 秒
    fragmentSize = 64,          // 有效范围 8..509 字节
    timeoutMs = 0               // <= 0 时使用默认超时
)
```

底层 JNI（参数必须显式传入）：

```kotlin
val response = OrbBleNative.nativeScanWifi(
    handle, ssidPrefix, scanTimeSeconds, fragmentSize, timeoutMs
)
```

返回结构：

```kotlin
data class OrbBleWifiScanResponse(
    val status: Int,                             // Wi-Fi 列表扫描的 C API 状态
    val results: List<OrbBleWifiScanResult>,  // 每项包含一个 ssid
    val deviceStatusCode: Int,                   // 设备端拒绝扫描请求时的状态码
    val errorMessage: String
)
```

行为说明：

- 固定通道为 FFE0 service、FF03 写特征和 FF07 Notify 特征。库先订阅 `FF07`，再在 `FF03` 上发起 Write Request，随后按 Fragment Index 重组连续的 Notify 分片。
- `scanTimeSeconds` 有效范围为 `1..60` 秒，`fragmentSize` 有效范围为 `8..509` 字节，`ssidPrefix` 为最长 16 字节且不含 NUL 的 UTF-8 前缀；JNI 层会先校验这些范围，避免 Kotlin `Int` 转换到 C `uint16_t` 时截断。
- `timeoutMs <= 0` 时，等待第一片的时间为 `scanTimeSeconds + 10` 秒；收到第一片后，后续分片的间隔超时固定为 1000 ms。
- `status == STATUS_OK` 时 `results` 即设备返回的 SSID 列表（单条 SSID 最长 32 字节），顺序由设备端按 RSSI 降序返回，库原样透传；空列表表示设备未扫到 Wi-Fi。
- 设备端返回非零状态码时，`status` 为 `STATUS_REMOTE_ERROR`，`deviceStatusCode` 同时带回设备状态码。
- 该调用是同步阻塞调用，不能在主线程执行；同一 handle 请勿并发执行其他 BLE 操作。

使用示例：

```kotlin
OrbBleClient().use { client ->
    // ... 扫描并连接目标设备 ...
    val response = client.scanWifi(ssidPrefix = "Office")
    when (response.status) {
        OrbBleNative.STATUS_OK ->
            response.results.forEach { Log.d("OrbBle", "SSID: ${it.ssid}") }
        OrbBleNative.STATUS_REMOTE_ERROR ->
            Log.e("OrbBle", "device rejected wifi scan: ${response.deviceStatusCode}")
        else ->
            Log.e("OrbBle", "wifi scan failed: ${response.errorMessage}")
    }
}
```

## 17. 完整配网流程示例

下面示例使用 AAR 自带的 `OrbBleClient`。如果业务必须直接调用 JNI，可按相同流程替换为 `OrbBleNative`。

```kotlin
class OrbBleProvisioningSession {
    suspend fun provision(ssid: String, password: String): String =
        kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) {
            OrbBleClient().use { client ->
                try {
                    val scan = client.scanDevices(timeoutMs = 5000)
                    check(scan.status == OrbBleNative.STATUS_OK) {
                        "scan failed: ${scan.errorMessage}"
                    }

                    val target = scan.devices
                        .filter { it.isConnectable }
                        .filter { it.deviceName.isNotBlank() }
                        .maxByOrNull { it.rssi }
                        ?: error("no connectable named BLE device found")

                    val connect = client.connectByAddress(target.deviceAddress, timeoutMs = 5000)
                    check(connect.status == OrbBleNative.STATUS_OK) {
                        "connect failed: ${connect.errorMessage}"
                    }

                    val mtu = client.getMtu()
                    check(mtu.status == OrbBleNative.STATUS_OK && mtu.mtu > 0) {
                        "get MTU failed: ${mtu.errorMessage}"
                    }

                    val wifi = client.configureWifi(ssid, password, timeoutMs = 15000)
                    check(wifi.status == OrbBleNative.STATUS_OK) {
                        "configure Wi-Fi failed: ${wifi.errorMessage}"
                    }
                    check(wifi.response?.result == 0) {
                        "device rejected Wi-Fi config: ${wifi.response?.reason.orEmpty()}"
                    }

                    var deviceIp: String? = null
                    for (attempt in 1..30) {
                        val ip = client.requestIp(timeoutMs = 1000)
                        check(ip.status == OrbBleNative.STATUS_OK) {
                            "request IP failed: ${ip.errorMessage}"
                        }
                        val response = ip.response ?: error("request IP returned empty response")

                        when (response.result) {
                            OrbBleNative.IP_RESULT_SUCCESS -> {
                                if (response.ip.isNotBlank()) {
                                    deviceIp = response.ip
                                    break
                                }
                            }
                            OrbBleNative.IP_RESULT_NOT_CONFIGURED -> {
                                error("device Wi-Fi is not configured: ${response.reason}")
                            }
                            OrbBleNative.IP_RESULT_CONFIGURE_FAILED -> {
                                error("device Wi-Fi configure failed: ${response.reason}")
                            }
                        }

                        if (attempt < 30) {
                            kotlinx.coroutines.delay(1000)
                        }
                    }

                    deviceIp ?: error("waiting for device IP timed out")
                } finally {
                    client.disconnect()
                }
            }
        }
}
```

## 18. 直接使用 C API

发布包提供 `include/OrbBle/orbble.h`。纯原生工程或需要扩展 JNI 时，可以直接使用 C API。

C API 比 AAR 当前 Kotlin/JNI 直接入口更完整，包含：

- `OrbBle_IsConnected`
- `OrbBle_ListCharacteristics`
- `OrbBle_ProtocolConfigureChannel`
- `OrbBle_ProtocolTransceive`
- `OrbBle_WaitForNotification`
- `OrbBle_WriteRequestAndWaitForNotification`
- `OrbBle_WriteCommandAndWaitForNotification`
- `OrbBle_WriteRequestAndPollRead`
- `OrbBle_SetWifiConfig`
- `OrbBle_GetIpAddress`

在 Android 自定义 JNI 中使用 C API 时，需要在 `JNI_OnLoad()` 中调用：

```cpp
OrbBle_Android_InitializeJavaVM(vm);
```

AAR 自带的 `libOrbBleJni.so` 已经做了这一步，普通 Kotlin 调用方不需要重复处理。

腕部蓝牙名称同步使用固定 `FFE0/FF06` 写请求，设备名数量为 `1..8`，单个名称为 `1..32` 个 UTF-8/ASCII 字节。公共 C API 会按当前 payload 校验所需 ATT MTU，不满足时返回失败并写入 `GetLastError`。

## 19. 常见问题排查

### 19.1 UnsatisfiedLinkError

检查：

- APK/AAB 是否包含 `libOrbBle.so` 和 `libOrbBleJni.so`。
- 应用 ABI 是否包含 `arm64-v8a` 或 `armeabi-v7a`。
- 是否在 x86/x86_64 模拟器上运行。
- R8/打包配置是否裁剪了 `com.orb.orbble.*` 或 `com.orb.orbble.bridge.*`。

### 19.2 扫描结果为空

检查：

- 系统蓝牙是否开启。
- Android 12+ 是否已授予 `BLUETOOTH_SCAN` 和 `BLUETOOTH_CONNECT`。
- Android 11 及以下是否已声明并授予 `ACCESS_FINE_LOCATION`。
- Android 11 及以下系统定位服务是否开启。
- 设备是否正在发送 BLE 广播。
- 设备是否广播了非空蓝牙名称。
- `neverForLocation` 是否影响了目标广播。
- 扫描窗口是否覆盖设备广播周期。

### 19.3 能扫描但无法连接

检查：

- 目标设备是否仍在广播。
- 目标设备是否已经被其他主机连接。
- 是否使用刚完成扫描返回的地址。
- 设备地址是否因 RPA 发生变化。
- 扫描结果中的 `isConnectable` 是否为 `true`。
- 目标设备是否提供可访问的 GATT service。

### 19.4 Wi-Fi 配网失败或超时

检查：

- FFE0 service 和 FF03 characteristic 是否存在。
- FF03 是否支持 Write Request 和读取。
- 设备是否返回固定长度配网响应。
- 配网响应 result 字段是否为 ASCII `'0'` 或 `'1'`。
- SSID 和 password 是否按字节计算超过 32 字节。
- 设备是否支持目标路由器频段和认证方式。

### 19.5 IP 一直处于 configuring

检查：

- 不要只判断 JNI 返回是否为非空，还要检查 `response.result`。
- IP 查询响应 result 字段是否为 ASCII `'0'..'3'`。
- 设备是否成功连接路由器。
- DHCP 是否成功。
- 单次 `nativeRequestIp()` 超时和整体等待超时是否分开设置。
- 不要在设备仍需通过 BLE 返回状态时提前断开 BLE。

### 19.6 需要腕部蓝牙名称同步

当前 AAR 的 `OrbBleNative` 和 `OrbBleClient` 已直接暴露腕部蓝牙同步。调用方式：

- 高层 Kotlin API：`client.syncWristBluetoothNames(deviceNames)`。
- 底层 JNI API：`OrbBleNative.nativeSyncWristBluetoothNames(handle, names)`。
- 发送前校验名称数量 `1..8`、单名长度 `1..32` 字节，并确认连接 MTU 足以承载一次 `FF06` Write Request。

### 19.7 Wi-Fi 列表扫描失败

检查：

- 设备是否暴露 FFE0 service、FF03 写特征和 FF07 Notify 特征，且 FF07 支持 Notify。
- 库内部会先订阅 `FF07` 再发起写请求；如果设备要求不同时序，确认固件与扫描协议一致。
- `scanTimeSeconds` 是否在 `1..60`、`fragmentSize` 是否在 `8..509`、`ssidPrefix` 是否不超过 16 字节。
- 设备固件是否支持 Wi-Fi 列表扫描并按分片协议返回 Notify 数据；分片字段不符合约束时返回 `STATUS_PROTOCOL_ERROR`。
- 超时时确认首片等待时间（`scanTimeSeconds + 10` 秒）是否足够设备完成 WLAN 扫描。
- `STATUS_REMOTE_ERROR` 时读取 `deviceStatusCode`，确认设备端拒绝原因。

## 20. 集成要点

- 本文描述 `OrbBle-android-1.1.9` 发布 AAR 的实际能力。
- 推荐优先使用 `OrbBleClient` 和 `OrbBlePermissions`。
- 直接使用 `OrbBleNative` 时，应用需要自行管理 `nativeCreate()` 返回的 handle，并最终调用 `nativeDestroy()`。
- BLE 调用是同步阻塞调用，应放在后台线程执行。
- Android 11 及以下的 `ACCESS_FINE_LOCATION` 需要应用侧声明和请求。
- AAR 仅提供 `arm64-v8a` 和 `armeabi-v7a`。
- 扫描结果默认过滤空名称设备，可用环境变量 `ORBBLE_ALLOW_UNNAMED_SCAN_RESULTS=1` 关闭过滤。
- 配网和 IP 查询的 result 字段在设备协议中是 ASCII 数字字符，JNI 返回后才是整数。
- 多设备批量配网使用 `client.provisionWifiBatch()`（见第 15 节），并发固定为 `min(设备数, 5)`；阻塞调用应放在后台线程。
- 失败后立即读取 `nativeGetLastError(handle)`。
- 开启混淆时建议应用侧添加 keep 规则。
- 腕部蓝牙名称同步可直接调用 `OrbBleClient.syncWristBluetoothNames()`，成功语义是设备接受 `FF06` Write Request。

## 21. 示例

本节给出可直接放进工程的完整示例，重点演示多设备并行配网。单设备流程的完整示例见第 17 节。

### 21.1 多设备并行配网完整示例

```kotlin
package com.example.provisioning

import android.util.Log
import com.orb.orbble.OrbBleBatchProvisionResult
import com.orb.orbble.OrbBleClient
import com.orb.orbble.OrbBleNative
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

private const val TAG = "OrbBleProvision"

/** 与 C API 的 OrbBleBatchProvisionState 一一对应。 */
private fun batchStateName(state: Int): String = when (state) {
    0 -> "QUEUED"
    1 -> "CONNECTING"
    2 -> "PROVISIONING"
    3 -> "SUCCEEDED"
    4 -> "FAILED"
    5 -> "REQUESTING_IP"
    else -> "UNKNOWN"
}

class BatchProvisioningSession {

    /**
     * 扫描一次建立快照，并按地址并行配网；返回「地址 -> IP」的成功结果。
     *
     * 该调用阻塞到所有选中设备到达终态（每台设备最多等待约 30 秒 IP 窗口），
     * 因此必须运行在 IO 调度器上，不要在主线程序列中调用。
     */
    suspend fun provision(
        addresses: List<String>,
        ssid: String,
        password: String,
        onProgress: (OrbBleBatchProvisionResult) -> Unit = {}
    ): Map<String, String> = withContext(Dispatchers.IO) {
        OrbBleClient().use { client ->
            val response = client.provisionWifiBatchWithProgress(
                deviceAddresses = addresses,
                ssid = ssid,
                password = password,
                scanTimeoutMs = 3000
            ) { progress ->
                // 回调可能运行在 native BLE 工作线程：只做日志，不要在这里操作 UI。
                Log.d(
                    TAG,
                    "[${progress.deviceIndex}] ${progress.deviceName} " +
                        "${batchStateName(progress.state)} total=${progress.totalElapsedMs} ms"
                )
                onProgress(progress)
            }

            if (response.status != OrbBleNative.STATUS_OK) {
                Log.e(TAG, "batch finished with error: ${response.errorMessage}")
            }

            response.results.forEach { result ->
                if (result.state == 3 && result.status == OrbBleNative.STATUS_OK) {
                    Log.i(TAG, "${result.deviceName} -> ${result.ipAddress}")
                } else {
                    Log.w(
                        TAG,
                        "${result.deviceName} failed: state=${batchStateName(result.state)} " +
                            "status=${result.status} reason=${result.reason}"
                    )
                }
            }

            response.results
                .filter { it.state == 3 && it.status == OrbBleNative.STATUS_OK }
                .associate { it.deviceAddress to it.ipAddress }
        }
    }
}
```

在 ViewModel 中调用：

```kotlin
viewModelScope.launch {
    // 先用普通扫描拿到地址，再提交批量配网。
    val addresses = withContext(Dispatchers.IO) {
        OrbBleClient().use { client ->
            client.scanDevices(timeoutMs = 5000).devices
                .filter { it.isConnectable && it.deviceName.startsWith("Orb-") }
                .map { it.deviceAddress }
        }
    }
    if (addresses.isEmpty()) {
        _state.value = "没有找到可连接的目标设备"
        return@launch
    }

    val provisioned = BatchProvisioningSession().provision(
        addresses = addresses,
        ssid = "MyWiFi",
        password = "MyPassword"
    ) { progress ->
        // 这里已经在 IO 线程，如需刷新界面请切回主线程。
    }

    _state.value = "配网完成：${provisioned.size}/${addresses.size} 台设备拿到 IP"
}
```

要点说明：

- 批量配网内部会重新扫描一次建立快照，传入的地址必须来自本机最近一次扫描结果；地址重复或无法匹配快照中的可连接设备时整批失败，`status` 为 `STATUS_INVALID_ARGUMENT` 或 `STATUS_DEVICE_NOT_FOUND`。
- 并发数固定为 `min(设备数, 5)`，超出的设备自动排队；连接失败按库内常量重试 3 次（不可配置）。
- 已配网设备在批量结束后由库自动断开并清理，不需要应用侧再调用 `disconnect()`。
- `OrbBleClient` 是 `Closeable`，用 `use {}` 保证 native handle 被释放；同一个 client 上不要并发执行其他 BLE 操作。
- 判定单台设备成功要用 `state == 3 && status == STATUS_OK`，不要只看 `status`；`ipAddress` 仅在设备成功返回 IP 时有值。

### 21.2 结果解读

```kotlin
val response = client.provisionWifiBatch(addresses, "MyWiFi", "MyPassword")

when {
    // 全部设备成功。
    response.status == OrbBleNative.STATUS_OK -> Unit

    // 批量本身成功执行，但有设备失败：逐项检查 results。
    response.results.isNotEmpty() -> {
        response.results
            .filter { it.state != 3 || it.status != OrbBleNative.STATUS_OK }
            .forEach { Log.w(TAG, "${it.deviceName}: ${it.reason}") }
    }

    // 参数或环境问题导致批量没有真正执行。
    else -> Log.e(TAG, "batch not started: ${response.errorMessage}")
}
```

常见失败原因：

```text
status=STATUS_DEVICE_NOT_FOUND   传入地址不在快照的可连接设备中
status=STATUS_INVALID_ARGUMENT   地址重复或为空
state=FAILED, status=STATUS_TIMEOUT       连接或 IP 查询超时，检查设备是否已配网成功
state=FAILED, wifiResult=1                设备拒绝 Wi-Fi 配置，检查 SSID / 密码 / 频段
```

批量失败排查可结合 `docs/troubleshooting/MultiDeviceWifiConfig_Diagnostics.md` 中的关键日志说明，并把 `OrbBle` 的 native 日志级别开到 DEBUG。
