# Linux 原生后端（M4）

扩展点：实现三类内部 BLE 接口，BlueZ D-Bus 负责控制与缓存，LE ATT socket 负责数据通道。当前未实现。

优先评估 libdbus-1。迁移 `src/fallback/LinuxDirectGatt.*`、`LinuxBluezState.h` 的行为和 `checks/vendor/LinuxBluezStateChecks.cpp` 场景，保留公共/随机地址、停扫等待、旧连接清理、LE 优先、BlueZ GATT fallback 与现有环境开关。缓存读取不得同步刷新 D-Bus 属性。
