# OrbBleScanDemo Windows 扫描崩溃问题分析报告

| 项目 | 内容 |
|---|---|
| 报告日期 | 2026-10-08 |
| 问题程序 | OrbBleScanDemo.exe（Windows x64） |
| 问题时间 | 2026-10-08 14:28:10，北京时间 |
| 进程 ID | 17780 |
| 崩溃线程 ID | 30160 |
| 分析依据 | 程序日志、崩溃转储、匹配模块的 PE 展开信息与反汇编、模块版本及数字签名 |
| 当前状态 | 已定位直接异常调用点；无效指针的产生原因仍需进一步确认 |

## 1. 分析结论

本次崩溃发生在启动 BLE 实时扫描约 17 ms 后，尚未进入设备连接、Wi-Fi 配网或 IP 获取阶段。

直接触发异常的是联软终端客户端组件 `MozartBreathCore.dll` 文件处理路径中的一次间接虚函数调用。该调用从内存中取出的函数指针指向 `0x000001590937D670`，CPU 尝试执行该地址时产生 `0xC0000005` 执行访问异常。这个地址不属于转储中记录的任何已加载 PE 模块。

调用栈表明，程序启动 Windows 设备枚举后，经过系统查询组件进入了联软模块的文件处理逻辑。首要排查方向是联软客户端兼容性、回调对象生命周期及虚函数指针有效性。

以上证据定位了直接异常调用点，但尚不能确定无效指针是联软模块自身的生命周期问题，还是更早发生的内存破坏所致。因此，当前不应将第三方软件内部缺陷视为已经完全确认的最终根因。

本次转储没有证据将该异常归因于并发连接数量、SSID、设备固件响应或此前观察到的 Windows GATT 等待。这些问题需要分别验证。

## 2. 问题现象与时间线

用户观察到的日志：

```text
[2026-10-08 14:28:10.538][ERROR] Crash dump written to OrbBleScanDemo_20261008_142810_pid17780.dmp.
```

这条日志表示异常发生后，诊断程序已成功保存转储。实际异常记录在它之前：

```text
[2026-10-08 14:28:10.404][ERROR] Unhandled exception captured. code=0xC0000005, address=000001590937D670.
```

| 时间 | 事件 | 含义 |
|---|---|---|
| 14:28:10.386 | 安装 Windows 未处理异常记录器 | 崩溃诊断初始化 |
| 14:28:10.387 | OrbBle_Create 返回 OK | BLE 会话创建成功 |
| 14:28:10.387 | 开始实时扫描，timeout_ms=5000 | 进入扫描流程 |
| 14:28:10.404 | 捕获执行访问异常 | 距扫描入口约 17 ms |
| 14:28:10.538 | 保存 .dmp 成功 | 距异常捕获约 134 ms |

该会话没有记录设备扫描结果回调、设备连接或配网操作。

相邻会话的表现：

- 前一次扫描于 14:27:50.472 正常结束，返回 18 台设备。
- 后一次扫描于 14:28:13.023 开始、14:28:18.071 正常结束，返回 18 台设备，进程 ID 为 5208。

因此，该日志呈现的是偶发崩溃。后一次扫描成功只能说明没有立即再次复现，不能证明问题已经消失。

## 3. 转储分析证据

### 3.1 异常记录与寄存器

| 项目 | 转储记录 |
|---|---|
| 异常码 | 0xC0000005，访问异常 |
| ExceptionInformation[0] | 8，表示执行访问，而非普通数据读写 |
| ExceptionInformation[1] | 0x000001590937D670，被访问的执行地址 |
| RIP | 0x000001590937D670 |
| RAX | 0x000001590937CE20 |
| RSP | 0x00000052433FE018 |
| 栈顶返回地址 | 0x00007FFDC4201779 |
| 返回地址所属模块 | MozartBreathCore.dll+0x1E1779 |

### 3.2 直接调用点

时间戳匹配的 `MozartBreathCore.dll` 反汇编显示，`MBCFile::action_close_file_handle` 函数中存在以下调用：

```text
MozartBreathCore.dll+0x1E1776: call qword ptr [rax+0x20]
MozartBreathCore.dll+0x1E1779: inc edi
```

转储内存中的 `[RAX+0x20]` 值正好为 `0x000001590937D670`，同时满足：

1. 间接调用目标与异常 RIP 完全相同。
2. 栈顶返回地址正好指向这条调用之后的指令。
3. 目标地址保存的是指针和字段形态的数据，执行该地址产生访问异常。

这将直接异常调用点定位到了联软模块的间接函数调用，而不仅是发现进程中加载了第三方 DLL。

### 3.3 关键调用链

以下按调用方向概括，完整栈见附录：

```text
OrbBle.dll
  → Windows.Devices.Enumeration.dll（系统设备枚举）
  → StructuredQuery.dll（系统查询组件）
  → MozartBreathCore.dll（联软文件处理路径）
  → MBCFile::action_close_file_handle 内的间接调用
  → 0x000001590937D670（无效执行目标）
  → 0xC0000005
```

库内帧缺少匹配的 PDB，因此保留模块偏移，没有为其赋予未经确认的函数名。

## 4. MozartBreathCore.dll 的身份

`MozartBreathCore.dll` 属于第三方终端管理/安全客户端组件，不是 Windows 系统库，也不是蓝牙驱动库。

| 核查项 | 结果 |
|---|---|
| 文件路径 | C:\Windows\LVUAAgentInstBaseRoot\system32\MozartBreathCore.dll |
| 产品名称 | MozartBreathCore |
| 文件版本 | 3.5.10820.5 |
| Authenticode 签名状态 | Valid，签名验证通过 |
| 签名主体 | 深圳市联软科技股份有限公司 |
| PE 时间戳 | 0x640ABA0D，与转储中的模块一致 |
| 客户端目录信息 | 同一安装目录包含 UniAccessAgent.exe 等程序 |

安装在 `C:\Windows` 下并不代表该文件由微软提供。上述版本、签名和安装目录支持将它识别为联软客户端组件。

同一崩溃进程还加载了该客户端的以下模块：

```text
Vozokopot.dll
MozartBreathOM.dll
MozartBreathFw.dll
MozartBreathBolo2.dll
MozartBreathProtect.dll
```

本次栈中出现的 `Windows.Devices.Enumeration.dll` 和 `StructuredQuery.dll` 是系统组件；它们调用过程中进入了联软模块的文件处理逻辑。扫描触发了这条链路，不代表联软模块本身是蓝牙扫描实现或蓝牙适配器驱动。

## 5. 已确认事实与待确认事项

| 项目 | 证据状态 |
|---|---|
| 崩溃发生在扫描初始化阶段 | 已确认：扫描入口后约 17 ms 即发生异常 |
| 异常属于无效地址执行 | 已确认：异常访问类型为 8 |
| 直接调用点位于联软模块 | 已确认：返回地址、反汇编指令和内存中的目标指针相互对应 |
| 联软模块属于第三方客户端 | 已确认：文件签名、版本和安装目录一致 |
| 回调对象已被释放后继续使用 | 待确认：可能的解释，当前转储不足以证明 |
| 虚表或函数指针被更早的内存写入破坏 | 待确认：需要更多内存和对象生命周期信息 |
| 客户端版本更新或兼容策略能解决问题 | 待验证：需要对照测试 |
| 本次崩溃与此前 GATT 等待具有同一根因 | 未建立关联：两者出现在不同执行阶段 |

## 6. 建议处理与验证方案

### 6.1 优先核查客户端兼容性

将本报告、原始转储和对应日志提供给终端客户端管理员或联软支持，重点核查：

- 客户端 `3.5.10820.5` 的文件操作处理与 Windows 设备枚举是否存在已知兼容问题。
- `MBCFile::action_close_file_handle` 中回调对象的注册、注销、销毁和并发访问流程。
- 间接调用时对象、虚表及函数指针的有效性。
- 是否存在适用的客户端更新或官方兼容策略。

### 6.2 执行对照测试

在未加载上述联软模块的另一台 Windows 机器上，使用同一份 Demo 和 OrbBle.dll、同型号蓝牙适配器重复启动扫描。尽量保持 Windows 版本、蓝牙驱动版本和扫描参数一致。

每次记录进程 ID、客户端版本、加载模块、扫描结果和崩溃情况。由于现象具有偶发性，应使用多次启动结果比较，不能仅用单次成功判断。

### 6.3 补充后续诊断材料

- 后续 Windows 构建保存与发布二进制匹配的 PDB，以定位 OrbBle.dll 内部帧。
- 再次复现时获取完整用户态转储，以检查回调对象、虚表、堆内存及其破坏来源。
- 继续记录每个独立进程的会话标识，避免将多个运行会话混为同一问题。

本报告提出诊断和验证建议，尚无客户端更新或兼容策略的实测结果。

## 7. 分析材料与方法说明

| 材料 | 仓库内位置 |
|---|---|
| 原始转储 | [OrbBleScanDemo_20261008_142810_pid17780.dmp](../../build-windows/OrbBleScanDemo_20261008_142810_pid17780.dmp) |
| 程序日志 | [OrbBleScanDemo.log](../../build-windows/OrbBleScanDemo.log)，目标会话从第 1958 行开始 |
| 转储解析脚本 | [inspect_dump.py](../../build-windows/crash-analysis/inspect_dump.py) |

转储大小：226,448 字节。

转储 SHA-256：

```text
6BA39CEDA444257FDCBC86300837588ADA21AD3F8CF68D939E591D6DB3B252D3
```

调用栈依据转储中的异常 CONTEXT、MemoryList 和匹配 PE 模块的 x64 unwind 记录重建。对于未执行的无效调用目标，首帧使用栈顶返回地址继续展开。分析过程中检查了对应模块时间戳，没有使用不匹配的符号文件。

辅助脚本只解析转储与 PE 文件，不执行目标程序或 DLL。它覆盖本次调用栈使用的展开指令，遇到不支持的记录或缺失内存会停止，不能代替通用调试器。

本次 MiniDump 未包含完整进程堆内存，且没有与 OrbBle.dll 匹配的 PDB，这限制了对无效指针来源及库内精确源码位置的判断。Windows Demo 和 OrbBle.dll 的文件修改时间均为 2026-09-30，磁盘上的对应二进制与转储模块时间戳一致。

## 附录：重建调用栈

```text
#00 0x000001590937D670
#01 MozartBreathCore.dll+0x1E1779  (MBCFile::action_close_file_handle 内)
#02 MozartBreathCore.dll+0x1C6C4A
#03 StructuredQuery.dll+0x2233D
#04 StructuredQuery.dll+0x2220B
#05 StructuredQuery.dll+0x22273
#06 StructuredQuery.dll+0x22076
#07 Windows.Devices.Enumeration.dll+0x3D7A
#08 Windows.Devices.Enumeration.dll+0x38BD
#09 Windows.Devices.Enumeration.dll+0xBB57
#10 Windows.Devices.Enumeration.dll+0xB263
#11 Windows.Devices.Enumeration.dll+0xA823
#12 OrbBle.dll+0x45B82
#13 OrbBle.dll+0x466D7
#14 OrbBle.dll+0x47AC2
#15 OrbBle.dll+0x46F7F
#16 OrbBle.dll+0x55D91
#17 OrbBle.dll+0x556CF
#18 ucrtbase.dll+0x21BB2
#19 kernel32.dll+0x17344
#20 ntdll.dll+0x526B1
```
