# OrbBle iOS Swift 示例

这是一个面向打包后 `OrbBle.xcframework` 的 Xcode + Swift 集成示例，用于验证链接、扫描、连接、Wi-Fi 配网和 IP 查询。

## 期望目录结构

- `../../xcframework/OrbBle.xcframework`
- `./OrbBleiOSDemo.xcodeproj`

## 从源码目录验证

如果你是在源码树中使用这个示例，而不是在已打包的 iOS 发布包中使用，先把 XCFramework 放到示例期望位置：

```bash
./stage_xcframework.sh /absolute/path/to/OrbBle.xcframework
```

然后执行构建：

```bash
./build_demo.sh
```

## 示例验证内容

- 通过 bridging header 导入 C 头文件
- 应用正确链接 `OrbBle.xcframework`
- 运行时能够调用 `OrbBle_Create()`
- 2 秒 BLE 扫描数量验证
- 按设备地址或设备名称连接
- 调用固定协议 `OrbBle_ConfigureWifi()`
- 调用固定协议 `OrbBle_RequestIp()`

BLE 扫描、连接、配网和 IP 查询需要在真机上验证；模拟器主要用于验证工程集成和界面逻辑。
