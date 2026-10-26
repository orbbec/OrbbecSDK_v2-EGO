# 并行配网关键日志

`MultiDeviceWifiConfigDemo` 默认启用 `ORBBLE_TRACE=1`，应用进度和 DLL 诊断写入同一日志。Windows 按完整日志行使用文件追加写入，避免两个文件流的文件位置竞争。

重新运行原来的压测命令即可，建议用 `--log-file` 指定新文件。只替换 DLL 会增加库诊断；同时替换本次构建的 demo 可以得到轮次、最终 status 和编译时间。

## 日志字段

| 日志标签 | 内容 |
|---|---|
| 应用进度 | `iteration`、设备名和地址、阶段；终态包含 `status`、各阶段耗时、IP 和原因 |
| `batch` | `batch_id`、设备数、`connect_limit`、`ip_mode`、`ip_barrier`、连接重试数、IP 等待上限；`stage=ip-begin` 记录统一 IP 阶段或单台设备的 IP 阶段开始 |
| `batch-connect` | 每台连接尝试的开始、结束、attempt、status 和耗时 |
| `batch-progress` | 批次与设备关联、阶段编号、status、分阶段耗时和终态原因 |
| `wifi-request` | A001 写入前的设备地址、SSID、SSID 字节长度、32 字节 SSID 字段的十六进制、密码字节长度、密码字段及整个请求的 SHA-256 |
| `protocol-io` | 准备、写入开始/完成、读取尝试次数、fallback、I/O 返回 status、响应长度与耗时 |
| `protocol-response` | 期望/实际命令、期望/实际长度、匹配标志、设备结果与文本、合法响应的十六进制 |
| Windows BLE GATT I/O | `id`、设备地址、特征 UUID、读写操作、MTA 排队时间、执行时间、GATT status 和字节数 |
| `batch-ip-wait` | 每台 IP 等待开始、`accepted_to_poll_ms`、响应分类、格式/I/O 失败次数、A001 失败的确认次数 |
| `batch-ip-round` | `ip_mode`、`round` 和 `device_index`，一次调度最多执行一次 A002；`round-robin` 的 round 属于整个批次，`independent` 的 round 属于各设备独立循环 |
| Windows BLE lifecycle | 地址、`generation`、旧/新状态、清理原因、`native_released` 和清理耗时；`ignore-old-callback` 表示旧连接回调被忽略 |
| `snapshot-refresh` | 按地址合并快照，记录可见、租用、连续缺失次数；找到的条目更新，缺失条目保留并继续计入尝试 |

`batch_id` 标识 SDK 中的一次批次调用；`session_id` 标识一次独立设备会话；`request_id` 是该会话内递增的 A001/A002 操作序号；`ip_query` 是该会话累计调用 RequestIp 的次数。这些是主机日志的关联字段，没有改变发给设备的简单协议，也不是设备回显的请求编号。

Windows GATT 日志的 `id` 标识底层单次读写，开始和结束使用同一个值。可通过设备地址和时间窗口对应到主机的 `request_id`。`mta_queue_ms` 从请求进入 MTA 调度前计时；特征查找现在也在 MTA 任务中执行，因此该字段还可能包含 GATT 开始前的特征发现耗时。`elapsed_ms` 从 GATT 操作开始计时，包含诊断写入开销。

## 核对请求是否一致

A001 请求固定为 68 字节：`A001` 4 字节、SSID 32 字节、密码 32 字节，文本后补零。

```text
[wifi-request] batch_id=1 session_id=2 request_id=1 ip_query=0 device_index=3 name="WristCam-L_..." address=54:14:fd:25:ec:3f command="A001" stage=write-begin bytes=68 ssid="orbbec-5G" ssid_bytes=9 password_bytes=18 ssid_field_hex=6F 72 62 62 65 63 2D 35 47 00 ... password_field_sha256=... request_sha256=... password=redacted
```

密码不会以明文或十六进制写入。`password_field_sha256` 对实际的 32 字节密码字段（包括补零）计算；`request_sha256` 对传给 GATT 的整个 68 字节请求计算。相同凭据的三台设备、各轮请求摘要应相同。若摘要不同，先定位哪一台、哪一轮以及 SSID 字段和密码摘要中的差异。

这些字段证明主机写入调用处的报文内容，实际设备接收和解析仍需与设备端日志比对。`stage=write-begin` 后若出现 I/O 失败，也不能据此判断报文已经送达设备；应同时检查写入完成的 status。

## 核对响应错配

```text
[protocol-response] batch_id=1 session_id=2 request_id=40 ip_query=39 ... expected=A002 actual="A001" bytes=69 expected_bytes=37 command_match=0 length_match=0 device_result=1 device_text="dhcp timeout" hex=41 30 30 31 31 ...
```

`command_match=0` 说明查询 A002 时读到另一命令的值。A001 初始结果、后续 A002 查询以及设备后来发布的 A001 结果均有对应记录，可以进一步对照设备实际处理时序。

`protocol-io stage=complete status=0` 表示读取到了非空值，并不代表该响应已通过上层协议校验或 Wi-Fi 已配网成功；最终结果应看 `protocol-response` 和设备终态 status。格式异常的响应仅记录长度、命令及 `payload=redacted`，避免把设备回显的 A001 请求中的密码写入日志。

## 调度及终态行为

并发数固定为 `min(设备数, 5)`（Linux 恒为 1），超出并发数的设备自动排队；连接重试次数为库内常量 3，不可配置。按是否达到全局 setup 屏障选择两种流程：

- **轮询模式**（并发数小于设备数，即 Linux 上任意批量或任一平台设备数超过 5）：最多 N 个建连/A001 任务同时执行，单台建连并通过链路探测后立即发送 A001，完成后让出任务名额处理下一台，保留已建立的连接。因此最终持有的连接数可以超过 N。等所有设备的建连/A001 任务结束（失败设备也计为结束），统一开始查询成功受理的设备，日志为 `ip_mode=round-robin ip_barrier=all-devices`。按选择顺序轮询 A002，例如三台均未完成时顺序为 `左 → 右 → ORB → 左 → 右 → ORB`，每轮每台最多查询一次，退避未到期的设备会跳过。不会先将一台设备查询到终态再访问下一台。
- **独立模式**（并发数不小于设备数）：每台设备独立建连、发送 A001、轮询自己的 A002，日志为 `ip_mode=independent ip_barrier=none`。健康设备查询及结束无需等待其他设备建连或查询完成，各设备的 round 独立计数。

轮询模式下，同一线程切换设备查询 IP 时，上一台 A002 查询结束到下一台 A002 查询开始至少间隔 100 毫秒，跨轮次切换也适用。已有的退避、清理及空闲时间计入间隔，只补足不足的部分；首次查询或连续查询同一台设备不额外增加该等待。等待期间若达到 30 秒截止时间，则不再发送新的查询。

两种模式均在设备得到 IP、明确失败或超时后立即清理并上报，不再查询。轮询模式的 30 秒 IP 窗口从统一 IP 阶段开始，前面其他设备的建连重试不消耗它；首轮等最后受理的 A001 满 3 秒，已有的等待时间会抵扣，不在每台设备前重复睡眠 3 秒。独立模式的 30 秒窗口从各台 A001 受理后开始，首次查询等待 3 秒，每台保留自己的截止时间与退避。`ip_elapsed_ms` 记录 IP 阶段耗时，`total_elapsed_ms` 包含设备的建连、配置、屏障等待（轮询模式）、IP 轮询和清理；排队到取得任务名额的时间单独记录为 `queue_elapsed_ms`。

两种模式的 30 秒 IP 窗口均只限制新 A002 查询的发起：到期前已经开始的查询仍保留完整的单次 5 秒事务超时，不按窗口剩余时间截短。最后一次查询即使跨过 30 秒，其返回的 IP 或明确失败仍正常处理；若仍在配网或查询失败，则按现有规则收尾，到期后不再发起新的 A002。因此 `ip_elapsed_ms` 可以超过 30000。

Windows 上每台连接阶段的全部尝试（重试次数为库内常量 3）、重试退避、扫描及探测共享 60 秒预算，单次原生获取/服务发现最多 30 秒，链路探测最多 2 秒。协议事务从验证及服务查找前开始计时，写入和读取共享预算。队列中超时的任务会取消执行；已开始的原生操作请求取消后仍须安全收尾，因此逻辑超时不保证所有原生资源立刻释放。状态表示本地资源所有权，`native_released=1` 不表示物理链路已确认断开。

| 情况 | 设备终态 status |
|---|---|
| 有效 A002 返回 IP | OK(0) |
| IP 仍配置中直到截止时间 | TIMEOUT(8) |
| 有效 A002 明确报告失败 | REMOTE_ERROR(10) |
| 链路已断开 | NOT_CONNECTED(4) |
| 持续格式异常或 A001 失败归属无法确认 | PROTOCOL_ERROR(9) |
| 持续底层 I/O 故障 | 保留对应错误 status |

旧 A001 accepted 可在剩余预算内重试；格式异常最多三次，一般 I/O 故障最多连续三次后结束。A002 读到 A001 failure 时保留结果和原因，再进行最多三次 A002 确认；有效 A002 解决归属，否则返回协议错误并携带原始失败原因。A001/A002 没有设备回显的请求序号，不直接把这种响应当作本次配网失败。不会分析或隐藏设备的具体失败文本。

断开、建连失败和析构共用幂等资源清理；撤销事件、关闭 GATT 会话和设备后清空句柄，不再等断开回调才能退出 Disconnecting。旧连接回调按代次拒绝更新新连接。取消尚未完成或关闭失败时进入 RecoveryFailed，恢复完成前禁止复用原生连接。

扫描通过 `OrbBle_RefreshScanSnapshot()` 按地址更新已有条目，索引保持稳定；缺失设备保留，正在租用的条目不替换。相同地址跨快照也只能由一个 session 使用。该新增 API 没有改变已有公开结构体布局；新版 Demo 需配套新版 DLL。

其他 SDK 使用场景需在首次创建会话前设置 `ORBBLE_TRACE=1`；环境开关首次读取后缓存。离线验证方法见 [检查说明](../../checks/README.md)，真实 BLE/AP 成功率仍需相同设备条件下复测。

## 三台同时建连超时且没有 A001

若全部设备只有 `before-connect`、30 秒 `connect-timeout`，重试后约 60 秒结束，且 `configure_ms=0、ip_ms=0、configured=0`，先检查主机建连阶段。这个阶段尚未发送 Wi-Fi 凭据，不能归因于密码或 A002 轮询顺序。

2026-10-13 15:53 的测试曾因 MSVC `/showIncludes` 中文输出编码与 Ninja 前缀不一致，导致依赖表为 `#deps 0`。旧 `AdapterWindows.cpp.obj` 没有按新 `PeripheralWindows.h` 重编译，实际创建设备后 `weak_from_this()` 为空；异步完成被丢弃，所有设备均超时。重新配置并完整重编译可消除这次对象文件不一致，后续增量构建必须保留头文件依赖。

连接诊断新增 `phase=from_bluetooth_address stage=begin` 和 `stage=callback`，包含 `generation、owner_valid、async_status、current、completion_queue_ms`；异常记录具体消息。缺少共享所有权时立即结束尝试，避免静默等待 30 秒。服务发现也记录开始和异常。
