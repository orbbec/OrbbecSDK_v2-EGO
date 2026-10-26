# Linux BlueZ 状态回归检查

在已安装项目 Linux 构建依赖的环境中运行：

```bash
cmake --preset linux
cmake --build --preset linux
ctest --preset linux
```

检查使用未初始化的 D-Bus connection，不需要 BlueZ 服务或蓝牙设备。若缓存读取意外调用同步属性刷新，会抛出异常使检查失败。覆盖新版和 legacy 后端的缓存状态、并行等待停扫、无效状态及等待超时。

真机复测时开启 `ORBBLE_TRACE=1`，观察 `cached_state=1, elapsed_ms=...` 以及 `A001/A002 write/read complete/failed`。停扫等待上限为 5 秒，状态日志不再发起同步 D-Bus 查询；A001/A002 的写入和轮询读取共用请求超时预算，socket/ATT 错误立即返回，空响应继续轮询。

# Windows 并行配网回归检查

在 VS2019/VS2022 的 x64 开发者命令行中执行：

```powershell
cmake --preset windows
cmake --build --preset windows
ctest --preset windows -R WindowsProvisioningChecks
```

检查编译实际 C API，注入可控 Peripheral 后端，不操作蓝牙适配器或 Wi-Fi。覆盖：6 台设备的建连并发 1/2/3 及默认 5 上限、保留全部连接、所有建连/A001 任务结束后统一查询的屏障、并发 1/2 时按选择顺序查询 `2,0,1,2,2`；并发等于或大于设备数时健康设备无需等待慢建连设备、每台独立查询 IP。还覆盖每台的退避/终态、超时及异常响应状态码、SSID/密码字段与补零、部分快照更新和跨快照地址租用。

Windows 原生资源状态检查覆盖无断开回调、旧连接代次、重复清理、取消未完成后的恢复、原生异步操作超时后才完成，以及 MTA 排队超时后禁止执行和线程内重入。这些是离线故障时序检查；真实 GATT Close/服务发现及多轮成功率需硬件日志验证。

还覆盖实际 Windows 适配器创建设备、前端 builder 和类型擦除后的弱引用所有权，以及缺失共享所有权时立即结束连接尝试。该检查经过生产适配器的编译单元，避免只在测试中直接 `make_shared` 而漏掉旧对象文件与新头文件不一致的问题。

MSVC + Ninja 构建现在统一编译器输出为 UTF-8，并探测实际 `/showIncludes` 前缀，确保头文件依赖能被 Ninja 识别。已有目录出现 `#deps 0` 或混用了新旧头文件时，重新配置后完整重编译一次：

```powershell
cmake --preset windows
cmake --build --preset windows --clean-first
ctest --preset windows -R WindowsProvisioningChecks
```
