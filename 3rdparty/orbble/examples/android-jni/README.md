# OrbBle Android JNI 示例说明

该目录提供 `OrbBle` 的 Android JNI 参考实现，用于说明如何把 C API 包装成 Android 侧可调用的 JNI 接口。

## 目录内容

- `OrbBleJni.cpp`
  JNI 桥接实现
- `OrbBleNative.kt`
  Kotlin 侧 native 接口声明
- `OrbBleScanDevice.kt`
  扫描结果数据结构
- `OrbBleWifiConfigResponse.kt`
  Wi-Fi 配网结果结构
- `OrbBleIpResponse.kt`
  IP 请求结果结构
- `OrbBleBatchProvisionResponse.kt`
  多设备并发配网终态结果结构
- `CMakeLists.txt`
  JNI 示例构建入口

## 构建关系

该目录的 `CMakeLists.txt` 会先引入仓库根目录工程，再额外构建 `OrbBleJni`：

- 先构建 `OrbBle`
- 再链接生成 `libOrbBleJni.so`

## 适用场景

- 需要了解 JNI 层如何映射 `OrbBle` C API
- 需要在自定义 Android 工程中复用 JNI 桥接思路
- 需要调试 Android 侧 `scan` / `connect` / `read` / `write` / `configure-wifi` / `request-ip` /
  `provision-wifi-batch`

## 多设备并发配网

`nativeProvisionWifiBatch()` 会重新创建一次原生扫描快照，再按传入的 BLE 地址匹配目标设备。匹配成功后，
它复用该快照中的原生外设对象并行连接、发送 Wi-Fi 配置、轮询 IP，避免为每台设备重复扫描。

- 传入地址必须来自近期扫描结果，且不能重复。
- 并发数固定为 `min(设备数, 5)`（Linux 平台恒为 1）；连接失败按库内常量重试 3 次。
- 调用会阻塞至全部设备进入终态，必须运行在 Android worker thread 或 coroutine IO dispatcher。
- 返回的 `OrbBleBatchProvisionResponse.results` 保留每台设备的连接、配网、IP 和总耗时。

## 说明

- 这是参考实现，不是独立发布产物
- 如果目标是应用集成，优先使用打包后的 AAR，而不是手动拷贝本目录源码
- 推荐结合根目录脚本 `scripts/build_android.ps1` 使用
