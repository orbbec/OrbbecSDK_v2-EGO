# Apple 原生后端（M6）

macOS / iOS 共用 CoreBluetooth 实现，扩展三类内部 BLE 接口。当前未实现。

ObjC++ delegate 使用独立事件队列；同步等待不得阻塞该队列。设备标识保留 opaque UUID，MTU/最大写入容量沿用基线语义。公开 `src/bindings/apple/OrbBleObjC.mm` 与 selector 保留。完成后再修改 XCFramework 打包链，移除过渡静态库。
