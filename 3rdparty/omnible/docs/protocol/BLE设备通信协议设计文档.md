# BLE 设备通信协议设计文档
| 文档版本 | 修改日期 | 说明 |
|---------|---------|------|
| V3.23 | 2026-09-03 | A003 请求帧字段顺序调整为 Scan Time、Fragment Size、Prefix；Scan Time 单位改为秒 |
| V3.22 | 2026-09-03 | A003 请求帧扩展为固定 24 字节，新增扫描时间与最大分包大小；响应改为连续 Notify 应用层分片，客户端按序重组 |
| V3.21 | 2026-09-03 | A003 固定写入 `0xFF03`、结果监听 `0xFF07`；客户端按 UUID 查找特征；Notify 订阅与 A003 写入严格串行；A003 结果超时统一为10秒 |
| V3.20 | 2026-09-01 | A003 请求报文改为固定 20 字节：前缀字段长度固定 16 字节，无需 Prefix Length 长度字段；不需要过滤时前缀字段全填 0x00 |
| V3.18 | 2026-09-01 | A003 改为按单包长度动态返回：按 RSSI 排序，在单个 Notify 容量内返回尽可能多的 SSID；补充 UTF-8 中文 SSID 约束 |
| V3.13 | 2026-07-31 | A004改为同步写响应模型：成功返回Write Response，失败返回ATT Error Response，不再通过Notify返回业务结果 |
| V3.12 | 2026-07-31 | 修正A003错误帧示例；A004数量上限调整为8并补充MTU约束；附录示例补充边界校验与分包说明 |
| V3.11 | 2026-07-30 | 统一规划：Write 0xFF03 / Notify 0xFF07；Wi-Fi扫描A003 + 腕部蓝牙同步A004 |
| V3.14 | 2026-08-24 | 新增配网协议(A001)与查询IP协议(A002) |
| V3.15 | 2026-08-24 | 根据实际代码核对修正A001/A002：定长字段、Write Request + Poll Read模型、服务UUID 0000ffe0 |
| V3.16 | 2026-08-24 | 章节按 A001/A002/A003/A004 顺序重新编排 |
| V3.17 | 2026-08-24 | 核对代码修正通道：A004 走 `0xFF06`（非 `0xFF03`）；服务 UUID 统一为 `0000ffe0` |
---
## 目录
- [1. 概述](#1-概述)
  - [1.1 角色定义](#11-角色定义)
  - [1.2 GATT 服务架构](#12-gatt-服务架构)
  - [1.3 GATT 操作串行队列](#13-gatt-操作串行队列)
  - [1.4 Notify 订阅与使能机制](#14-notify-订阅与使能机制)
  - [1.5 完整交互时序](#15-完整交互时序)
  - [1.6 传输保障](#16-传输保障)
  - [1.7 安全设计](#17-安全设计)
- [2. 配网协议（A001）](#2-配网协议a001)
  - [2.1 请求帧（客户端 → 设备端）](#21-请求帧客户端--设备端)
  - [2.2 响应帧（设备端 → 客户端）](#22-响应帧设备端--客户端)
- [3. 查询IP协议（A002）](#3-查询ip协议a002)
  - [3.1 请求帧（客户端 → 设备端）](#31-请求帧客户端--设备端)
  - [3.2 响应帧（设备端 → 客户端）](#32-响应帧设备端--客户端)
- [4. Wi-Fi扫描协议（A003）](#4-wifi扫描协议a003)
  - [4.1 请求帧（客户端 → 设备端）](#41-请求帧客户端--设备端)
  - [4.2 响应帧（设备端 → 客户端）](#42-响应帧设备端--客户端)
- [5. 腕部蓝牙同步协议（A004）](#5-腕部蓝牙同步协议a004)
  - [5.1 同步类型定义](#51-同步类型定义)
  - [5.2 请求帧（客户端 → 设备端）](#52-请求帧客户端--设备端)
  - [5.3 同步响应（设备端 → 客户端）](#53-同步响应设备端--客户端)
- [附录 A：Android 客户端实现](#附录-aandroid-客户端实现)
- [附录 B：Wi-Fi扫描设备端实现（C）](#附录-bwifi扫描设备端实现c)
- [附录 C：蓝牙同步设备端实现（C）](#附录-c蓝牙同步设备端实现c)

---

# 1. 概述

## 1.1 角色定义

| 角色 | 职责 |
|-----|------|
| 客户端（GATT Client） | 运行在手机/平板等宿主设备上的应用程序，负责发起连接、服务发现、MTU协商、订阅通知、下发指令、接收并解析数据。 |
| 设备端（GATT Server） | IoT硬件设备，负责广播GATT服务、响应客户端写请求、主动Notify数据、执行Wi-Fi扫描。 |

## 1.2 GATT 服务架构

| 元素 | UUID | 属性权限 | 作用 |
|-----|------|---------|------|
| Wi-Fi Config Service | `0000FFE0-0000-1000-8000-00805F9B34FB` | - | 自定义服务容器 |
| Write Characteristic | `0000FF03-0000-1000-8000-00805F9B34FB` | Write Request（带响应） | 客户端→设备：A001 配网 / A002 IP 查询指令写入与轮询读取 |
| A004 Characteristic | `0000FF06-0000-1000-8000-00805F9B34FB` | Write Request（带响应） | 客户端→设备：A004 腕部蓝牙名称同步 |
| Notify Characteristic | `0000FF07-0000-1000-8000-00805F9B34FB` | Notify Only | 设备→客户端：主动推送异步结果（如 A003） |

### 通信通道

| 通道 | UUID | 方向 | 用途 |
|------|------|------|------|
| Write | `0xFF03` | 客户端 → 设备端 | A001 配网 / A002 IP 查询：指令写入与轮询读取 |
| A004 | `0xFF06` | 客户端 → 设备端 | A004 腕部蓝牙名称同步写入 |
| Notify | `0xFF07` | 设备端 → 客户端 | A003 异步扫描结果推送 |

## 1.3 GATT 操作串行队列

客户端必须维护一个FIFO操作队列，所有GATT请求（MTU协商、订阅通知、写入指令）排队串行执行。Notify 订阅和 A003 写入属于同一条严格有序链路：必须先完成 `setCharacteristicNotification` 与 CCCD（UUID `0x2902`）写入，等待 `onDescriptorWrite` 返回成功后，才能向 A003 写特征发起写请求。仅当当前操作的回调（`onMtuChanged` / `onDescriptorWrite` / `onCharacteristicWrite`）返回成功后，才能执行下一个任务；任何一步失败都不得继续发送 A003。

## 1.4 Notify 订阅与使能机制

Notify 是 GATT Server（设备端）主动向 GATT Client（客户端）推送数据的机制，需经以下两步完成通道建立：

| 步骤 | 角色 | 动作 | 说明 |
|-----|-----|------|------|
| ① 订阅 | 客户端 | 向 Notify 特征的 CCCD（UUID 0x2902）写入 `0x0100` | 客户端表达"我要接收推送"的意图 |
| ② 使能 | 设备端 | 收到 `0x0100` 后，内部标记 Notify 为 Enabled 状态 | 设备端真正打开推送通道 |

**CCCD 写入值规范**（蓝牙核心规范定义）：

| 写入值 | 含义 |
|-------|------|
| `0x0000` | 禁用通知/指示 |
| `0x0100` | 启用通知（Notify） |
| `0x0200` | 启用指示（Indicate） |

> 本方案使用 `0x0100`，值固定，不可自定义。

> 本节仅适用于需要异步结果回传的协议（如 `A003`）。`A004` 使用同步写响应，不依赖 Notify。

## 1.5 完整交互时序
```

│   客户端    │                    │   设备端    │
│  (App)      │                    │  (Device)   │
└──────┬──────┘                    └──────┬──────┘
       │                                  │
       │  1. Connect                      │
       │─────────────────────────────────>│
       │                                  │
       │  2. Discover Services             │
       │─────────────────────────────────>│
       │                                  │
       │  3. Discover Characteristics     │
       │─────────────────────────────────>│
       │                                  │
       │  4. Request MTU (517)            │
       │─────────────────────────────────>│
       │<─────────────────────────────────│
       │  5. onMtuChanged                  │
       │                                  │
       │  6. Enable Notification          │
       │     (setCharacteristicNotification│
       │      + Write CCCD 0x0100)        │
       │─────────────────────────────────>│
       │<─────────────────────────────────│
       │  7. onDescriptorWrite (订阅成功)  │
       │                                  │
       │  8. Write Request (A003:0xFF03 /   │
       │     A004:0xFF06)                  │
       │─────────────────────────────────>│
       │<─────────────────────────────────│
       │  9. Write Response / Error Response │
       │                                  │
       │  [A003: 设备继续处理请求...]      │
       │                                  │
       │<─────────────────────────────────│
       │  10. Notify Fragments (仅A003)     │
       │                                  │
       │  11. onCharacteristicChanged      │
       │─────────────────────────────────>│
       │                                  │
```

> `A003`：在步骤 9 收到 Write Response 后，继续等待 Notify 结果（通道 `0xFF03` 写 / `0xFF07` 收）。
> `A004`：走 `0xFF06` 特征，不走 Notify。设备端在当前 Write Request 内完成校验与保存；成功返回 Write Response，失败返回 ATT Error Response，流程在步骤 9 结束。
> 若当前连接仅执行 `A004`，可省略步骤 6~7 的 Notify 订阅流程。

## 1.6 传输保障

| 机制 | 说明 |
|------|------|
| MTU协商 | 连接后优先请求512字节。A003 根据实际协商的 ATT MTU 决定单个 Notify 可返回的数据量；A004 的 MTU 要求见 5.2.2。 |
| A003 应用层分包 | 设备端按请求 Fragment Size 和实际 ATT MTU 连续发送多个 Notify 分片；除最后一片外每片等于实际分片长度。客户端按 Fragment Index 重组。 |
| 超时控制 | `A003`：Write Response 后等待第一片，第一片应在 Scan Time + 10 s 内到达；后续分片建议 1 s 间隔超时；`A004`：单次GATT写操作5秒无回调视为失败。 |
| 重试策略 | 超时或校验失败后，仅通过UI"重试按钮"触发，禁止自动无限重试。 |
| 数据校验 | `A003`：校验 Command Code、Status、Fragment Index/Count、Total SSID Count、Total Payload Length、当前分片长度、SSID 条目边界与 UTF-8；`A004`：以写回调成功/失败为准。 |

## 1.7 安全设计

| 层面 | 要求 |
|------|------|
| BLE连接加密 | 强制使用BLE加密连接（Just Works或Passkey Entry配对）。 |
| 数据校验（可选） | 若设备端资源允许，可在数据包末尾附加CRC16校验字段。 |

---

# 2. 配网协议（A001）

配网协议用于客户端向设备端下发 Wi-Fi 网络凭证（SSID、密码），使设备能够连接至指定 Wi-Fi 网络。本协议采用 **Write Request + Poll Read** 模型，在同一特征（0xFF03）上先写入请求，再轮询读取响应。

> **服务与特征：** 服务 UUID 0000ffe0-0000-1000-8000-00805f9b34fb，特征 UUID 0000ff03-0000-1000-8000-00805f9b34fb（读写共用）。

## 2.1 请求帧（客户端 → 设备端）

客户端通过 Write Request 将配网请求帧写入 0xFF03 特征。请求帧采用**定长字段**格式，共 68 字节：

| 偏移 | 字节数 | 字段 | 说明 |
|-----|-------|------|------|
| 0 | 4 | Command Code | 固定值 A001（ASCII） |
| 4 | 32 | SSID | Wi-Fi SSID 字符串（UTF-8/ASCII），右侧以 0x00 填充 |
| 36 | 32 | Password | Wi-Fi 密码字符串（UTF-8/ASCII），右侧以 0x00 填充 |

**字段约束：**

| 约束项 | 限制 |
|-------|------|
| SSID 有效长度 | 1~32 字节（不含尾随 0x00） |
| Password 有效长度 | 0~32 字节（不含尾随 0x00，空密码以全 0x00 表示） |
| 请求帧总长度 | 固定 68 字节 |

**示例：**

```
帧数据（68 字节）:
  41 30 30 31  4D 79 57 69 46 69 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
  ──A001──  ──SSID (32 bytes, 0x00 padded)────────────────────────────────────────────────────────────────
  31 32 33 34 35 36 37 38 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
  ──Password (32 bytes, 0x00 padded)──────────────────────────────────────────────────
```

## 2.2 响应帧（设备端 → 客户端）

设备端收到 Write Request 后立即返回 Write Response 确认接收，然后在内部处理配网请求。客户端通过轮询读取 0xFF03 特征获取响应。响应帧采用**定长字段**格式，共 69 字节：

| 偏移 | 字节数 | 字段 | 说明 |
|-----|-------|------|------|
| 0 | 4 | Command Code | 固定值 A001（ASCII） |
| 4 | 1 | Result | 结果码，ASCII 字符：'0'（成功）或 '1'（失败） |
| 5 | 64 | Reason | 结果描述字符串（UTF-8/ASCII），右侧以 0x00 填充 |

**Result 字段定义：**

| 值 | 含义 |
|---|------|
| '0' (0x30) | 配网成功，设备已开始连接 Wi-Fi |
| '1' (0x31) | 配网失败，Reason 字段包含失败原因描述 |

**示例（成功）：**

```
Reason = "OK"
响应帧（69 字节）:
  41 30 30 31  30  4F 4B 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
  ──A001──  ─R─ ──Reason (64 bytes, 0x00 padded)──────────────────────────────────────────────────────────────────────────────────────────────
```

**示例（失败）：**

```
Reason = "Invalid SSID"
响应帧（69 字节）:
  41 30 30 31  31  49 6E 76 61 6C 69 64 20 53 53 49 44 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
  ──A001──  ─R─ ──Reason (64 bytes, 0x00 padded)──────────────────────────────────────────────────────────────────────────────────────────────
```

> **注意：** 配网成功后，Wi-Fi 连接是异步过程。设备端返回 Result='0' 仅表示已接受凭证并开始连接。客户端可通过 **3. 查询IP协议（A002）** 轮询设备是否成功获取 IP 地址。

# 3. 查询IP协议（A002）

查询IP协议用于客户端查询设备端当前分配的 IP 地址。本协议采用 **Write Request + Poll Read** 模型，在同一特征（0xFF03）上先写入请求，再轮询读取响应。

> **服务与特征：** 服务 UUID 0000ffe0-0000-1000-8000-00805f9b34fb，特征 UUID 0000ff03-0000-1000-8000-00805f9b34fb（读写共用）。

## 3.1 请求帧（客户端 → 设备端）

客户端通过 Write Request 将查询请求帧写入 0xFF03 特征。请求帧仅含 Command Code，共 4 字节：

| 偏移 | 字节数 | 字段 | 说明 |
|-----|-------|------|------|
| 0 | 4 | Command Code | 固定值 A002（ASCII） |

**示例：**

```
帧数据: 41 30 30 32
        ──A002──
```

设备端收到请求后，立即返回 Write Response 表示已接收指令，然后在内部获取 IP 地址信息。客户端通过轮询读取 0xFF03 特征获取响应。

## 3.2 响应帧（设备端 → 客户端）

设备端将查询结果写入 0xFF03 特征，客户端通过轮询读取获取。响应帧采用**定长字段**格式，共 37 字节：

| 偏移 | 字节数 | 字段 | 说明 |
|-----|-------|------|------|
| 0 | 4 | Command Code | 固定值 A002（ASCII） |
| 4 | 1 | Result | 结果码，ASCII 字符：'0'、'1'、'2'、'3' |
| 5 | 32 | Text | 文本字段（UTF-8/ASCII），右侧以 0x00 填充。成功时为 IP 地址，失败时为原因描述 |

**Result 字段定义：**

| 值 | 常量 | 含义 | Text 字段内容 |
|---|------|------|-------------|
| '0' (0x30) | OMNIBLE_IP_RESULT_SUCCESS | 成功，已获取 IP 地址 | IP 地址字符串，如 192.168.1.100 |
| '1' (0x31) | OMNIBLE_IP_RESULT_NOT_CONFIGURED | Wi-Fi 未配置 | 失败原因描述 |
| '2' (0x32) | OMNIBLE_IP_RESULT_CONFIGURING | 正在获取 IP 地址（DHCP 进行中） | 状态描述 |
| '3' (0x33) | OMNIBLE_IP_RESULT_CONFIGURE_FAILED | 获取 IP 地址失败 | 失败原因描述 |

**示例（成功）：**

```
IP = "192.168.1.100"
响应帧（37 字节）:
  41 30 30 32  30  31 39 32 2E 31 36 38 2E 31 2E 31 30 30 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
  ──A002──  ─R─ ──Text (32 bytes, 0x00 padded)────────────────────────────────────────────────────────────────────
```

**示例（失败）：**

```
未连接 Wi-Fi
响应帧（37 字节）:
  41 30 30 32  31  4E 6F 74 20 63 6F 6E 6E 65 63 74 65 64 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
  ──A002──  ─R─ ──Text (32 bytes, 0x00 padded)────────────────────────────────────────────────────────────────────
```

> **注意：** 客户端需在 Write Request 成功后轮询读取 0xFF03 特征，直到获取到非空响应或超时。Result='2'（CONFIGURING）表示 DHCP 仍在进行中，客户端应继续轮询。

# 4. Wi-Fi扫描协议（A003）

Wi-Fi 扫描功能由客户端发送扫描指令，设备端按 RSSI 降序返回 SSID 列表。A003 采用应用层分包方案：设备端可连续发送多个 Notify，客户端按分片字段重组完整结果。

## 4.1 请求帧（客户端 → 设备端）

**通道**：Write Characteristic（`0xFF03`）

**格式**（固定 24 字节）：

```
┌──────────────────────────────────────────────────────────────────────────┐
│ Offset  │ Field          │ Length │ Byte Order     │ Note                 │
├─────────┼────────────────┼────────┼────────────────┼──────────────────────┤
│ 0 ~ 3   │ Command Code   │ 4 B    │ ASCII          │ "A003"               │
│ 4 ~ 5   │ Scan Time      │ 2 B    │ Little-Endian  │ 单位 秒              │
│ 6 ~ 7   │ Fragment Size  │ 2 B    │ Little-Endian  │ 单位字节             │
│ 8 ~ 23  │ Prefix         │ 16 B   │ -              │ UTF-8，0x00 填充      │
└─────────┴────────────────┴────────┴────────────────┴──────────────────────┘
```

**字段约束：**

1. Scan Time 为 uint16 小端序，单位为秒（`s`），有效范围 `1~60`；推荐默认值 `2`。
2. Fragment Size 为 uint16 小端序，单位字节，表示客户端允许的单个 Notify 应用层分片最大长度，有效范围 `8~509`；本库默认值为 `64`。
3. 设备端实际分片长度 `P` 必须满足 `P = min(Fragment Size, ATT MTU - 3, 509)`。若 `ATT MTU - 3 < 8`，设备端无法发送合法分片，应返回 `Status Code = 0x03`。
4. Scan Time、Fragment Size 超出有效范围，或 Prefix 编码非法时，设备端不执行扫描，并返回 `Status Code = 0xFF`。
5. 请求帧固定 24 字节，客户端发送前应确保协商后的 ATT MTU 不小于 `27`（即 `24 + 3`）。
6. Prefix 固定 16 字节。有效前缀长度为 `0~16` 字节，不足 16 字节时以 `0x00` 填充；不需要过滤时 16 字节全部填 `0x00`。有效前缀必须为合法 UTF-8 且不能包含 `\0`。Prefix 匹配采用大小写敏感的 UTF-8 原始字节前缀匹配，不做大小写转换、Unicode 规范化或转码。
7. 示例：Scan Time=`2 s`，Fragment Size=`64`，Prefix=`"办公"`：

```
41 30 30 33 02 00 40 00 E5 8A 9E E5 85 AC 00 00 00 00 00 00 00 00 00 00
│─A003─┤ │Time┤ │Size┤ │─────Prefix（6字节有效 + 10字节填充）─────┤
```

设备端收到合法请求后先返回 Write Response。Wi-Fi 扫描和结果通知均为异步过程。

## 4.2 响应分片（设备端 → 客户端）

**通道**：Notify Characteristic（`0xFF07`）

设备端将一个完整扫描结果拆分为一个或多个 A003 分片，并按 Fragment Index 从 0 开始连续发送 Notify。所有分片具有相同的 Total Fragment Count、Total SSID Count 和 Total Payload Length；客户端按顺序重组。

### 4.2.1 分片帧结构

```
┌──────────────────────────────────────────────────────────────────────────┐
│ Offset  │ Field               │ Length │ Byte Order     │ Note           │
├─────────┼─────────────────────┼────────┼────────────────┼────────────────┤
│ 0 ~ 3   │ Command Code        │ 4 B    │ ASCII          │ "A003"         │
│ 4       │ Status Code         │ 1 B    │ -              │ 见错误码定义     │
│ 5 ~ 6   │ Fragment Index      │ 2 B    │ Little-Endian  │ 从 0 开始       │
│ 7 ~ 8   │ Fragment Count      │ 2 B    │ Little-Endian  │ 总分片数         │
│ 9 ~ 10  │ Total SSID Count    │ 2 B    │ Little-Endian  │ 总 SSID 数       │
│ 11 ~ 12 │ Total Payload Length│ 2 B    │ Little-Endian  │ 全部 SSID 数据长度│
│ 13 ~ 14 │ Payload Length      │ 2 B    │ Little-Endian  │ 当前分片数据长度  │
│ 15 ~    │ Payload             │ N B    │ -              │ 当前分片数据     │
└─────────┴─────────────────────┴────────┴────────────────┴────────────────┘
```

分片头固定 15 字节。除最后一个分片外，每个分片的 Payload Length 应尽量达到 `P - 15`；最后一个分片可以更小。设备端不得拆分单个 SSID 条目，SSID 条目必须完整落在同一个分片内；若剩余空间不足，应提前结束当前分片。

### 4.2.2 Payload 编码

Payload 是完整的 SSID 条目流：

```
┌──────────────────────────────┐
│ SSID Length (1B)             │
│ SSID Value (1~32B, UTF-8)    │
│ ...                          │
└──────────────────────────────┘
```

约束：

1. Total SSID Count 表示全部结果中的 SSID 总数，最大 255。
2. Total Payload Length 为所有 `1 + SSID Length` 的总和，最大 255 * 33 = 8415 字节。
3. 每个分片的 Payload Length 必须大于 0；空结果不发送业务分片，而是发送一个仅包含分片头的空结果帧。
4. Fragment Count 最小为 1；具体数量由设备端按“单个 SSID 条目不跨分片”和 `P - 15` 容量计算，不使用固定字节数硬切分。若结果为空或错误，Fragment Count 固定为 1，Payload Length 为 0。
5. 客户端校验同一轮扫描中所有分片的 Status、Fragment Count、Total SSID Count、Total Payload Length 一致，且 Fragment Index 覆盖 `0~Fragment Count-1`。
6. 客户端按 Fragment Index 顺序拼接 Payload，并校验拼接后的长度等于 Total Payload Length，条目数量等于 Total SSID Count。

### 4.2.3 分包规则

设备端扫描完成后：

1. 过滤隐藏 SSID、空 SSID、长度不在 `1~32` 字节内的 SSID，以及非 UTF-8 编码的 SSID。
2. 如请求携带非空 Prefix，仅保留以该 Prefix 开头的 SSID。
3. 对 SSID 原始字节完全相同的多条记录，仅保留 RSSI 最大的一条。
4. 按 RSSI 降序生成 SSID 条目流。
5. 使用实际分片长度 `P` 尽量装入完整 SSID 条目；若当前分片剩余空间不足容纳下一条完整 SSID，则结束当前分片并开启下一分片。
6. 按顺序发送所有分片；不重发、不乱序、不发送应用层确认帧。

示例：

```
P = 509
每个分片 Payload 容量 = P - 15 = 494
SSID 条目流总长度 = 1000

若按完整 SSID 条目切分后得到边界 494 / 988 / 1000，
则 Fragment Count = 3：
分片 0 Payload Length = 494
分片 1 Payload Length = 494
分片 2 Payload Length = 12
```

### 4.2.4 错误码定义

| 错误码 | 值 | 说明 | 客户端处理 |
|-------|---|------|-----------|
| 成功 | `0x00` | 扫描正常完成 | 重组并解析完整结果 |
| Wi-Fi 模块异常 | `0x01` | Wi-Fi 硬件或驱动异常 | 提示设备 Wi-Fi 异常 |
| 扫描超时 | `0x02` | 设备内部扫描超时 | 提示扫描超时，请重试 |
| 分包参数错误 | `0x03` | Fragment Size 或 ATT MTU 不足 | 提示调整分包参数或 MTU |
| 通用错误 | `0xFF` | 请求格式、Prefix、Scan Time 非法或未知错误 | 提示获取 Wi-Fi 列表失败 |

错误帧固定为单分片：Fragment Index=0，Fragment Count=1，Total SSID Count=0，Total Payload Length=0，Payload Length=0。

### 4.2.5 数据示例

**空结果**：

```
41 30 30 33 00 00 00 01 00 00 00 00 00 00 00
│─A003─┤ │St│ │Index┤ │Count┤ │SSIDTotal┤ │PayloadTotal┤ │PayloadLen┤
```

**单分片结果 `["Home", "Office_5G"]`**：

```
41 30 30 33 00 00 00 01 00 02 00 10 00 10 00
04 48 6F 6D 65
09 4F 66 66 69 63 65 5F 35 47
```

**错误结果**（Wi-Fi 模块异常）：

```
41 30 30 33 01 00 00 01 00 00 00 00 00 00 00
```

### 4.2.6 接收与超时

客户端在收到 Write Response 后开始等待 Notify 分片：

1. 第一片必须在 `Scan Time + 10 s` 内到达。
2. 后续分片之间建议使用 `1 s` 间隔超时。
3. 任一分片校验失败、超时、重复、乱序或总数不匹配时，丢弃本轮已收数据并返回传输失败。
4. 客户端不得把多个 A003 轮次的数据混合重组；收到新的第一片后，应丢弃旧轮次未完成的数据。

# 5. 腕部蓝牙同步协议（A004）

客户端向设备端同步腕部蓝牙设备名称列表，支持设备间蓝牙同步功能。

`A004` 为同步指令：设备端在当前 `Write Request` 内完成参数校验、数据解析和存储，结果不通过 Notify 返回。

若当前连接仅用于 `A004`，客户端可直接在 MTU 协商完成后发送写请求，无需先订阅 Notify。

## 5.1 同步类型定义

| Sync Type | 值 | 说明 |
|-----------|---|------|
| 腕部蓝牙同步 | `0x01` | 同步腕部设备的蓝牙名称列表 |

## 5.2 请求帧（客户端 → 设备端）

**通道**：A004 Characteristic（`0xFF06`）

### 5.2.1 帧结构

```
┌────────────────────────────────────────────────────────────────┐
│ Offset  │ Field              │ Length │ Byte Order │ Note      │
├─────────┼────────────────────┼────────┼────────────┼───────────┤
│ 0 ~ 3   │ Command Code       │ 4 B    │ ASCII      │ "A004"    │
│ 4       │ Sync Type          │ 1 B    │ -          │ 0x01      │
│ 5 ~ 6   │ Total Length       │ 2 B    │ Little-Endian │ 从偏移7起│
│ 7       │ Device Count       │ 1 B    │ -          │ 1~8       │
│ 8       │ Device #1 Length   │ 1 B    │ -          │ 1~32      │
│ 9 ~     │ Device #1 Name     │ N B    │ UTF-8      │ 设备名称   │
│ ...     │ Device #N...       │ ...    │ -          │           │
└────────────────────────────────────────────────────────────────┘
```

### 5.2.2 字段说明

| 字段 | 类型 | 说明 |
|------|------|------|
| **Command Code** | string / ASCII (4 bytes) | 固定 `"A004"` |
| **Sync Type** | uint8 | 固定 `0x01` |
| **Total Length** | uint16 / Little-Endian | 从偏移7到包末尾的字节数 |
| **Device Count** | uint8 | 蓝牙设备名称数量（1~8） |
| **Device #N Length** | uint8 | 第N个设备名称的字节长度（1~32） |
| **Device #N Name** | bytes | 第N个设备名称的UTF-8编码 |

> `A004` 请求帧不支持应用层分包，必须通过一次 `Write Request` 完整发送。
> 在 `Device Count <= 8` 且 `Device Name Length <= 32` 的约束下，单帧最大长度为 272 字节，
> 因此客户端发送前应确保协商后的 ATT MTU 不小于“当前请求帧长度 + 3”。
> 对最大 272 字节请求帧，所需 ATT MTU 为 275；较短请求帧可按实际长度降低要求。

### 5.2.3 数据示例

**同步 `["Phone-A", "Watch-B"]`**：

```
41 30 30 34    ← Command Code = "A004"
01             ← Sync Type = 0x01
11 00          ← Total Length = 17（小端序）
02             ← Device Count = 2

07             ← Device #1 Length = 7
50 68 6f 6e 65 2d 41   ← Device #1 Name = "Phone-A"

07             ← Device #2 Length = 7
57 61 74 63 68 2d 42   ← Device #2 Name = "Watch-B"
```

## 5.3 同步响应（设备端 → 客户端）

**通道**：`A004` 仅使用当前 `Write Request` 的同步结果，不通过 Notify Characteristic（`0xFF07`）返回业务响应帧。

### 5.3.1 成功语义

当设备端完成以下全部步骤后：

1. 校验 `Command Code / Sync Type / Total Length / Device Count`
2. 解析全部设备名称并完成边界检查
3. 将数据保存到设备端持久化存储

设备端返回标准 **Write Response**，客户端收到：

- Android：`onCharacteristicWrite(..., status = GATT_SUCCESS)`
- iOS / 其他平台：对应的写成功回调

收到写成功回调即表示 **A004 同步成功**，无需再等待额外的 Notify 或读取结果。

### 5.3.2 失败语义

若设备端在当前写事务内发现参数错误、长度错误、名称格式错误或存储失败，应拒绝本次写请求并返回 **ATT Error Response**。

客户端收到写失败回调即表示 **A004 同步失败**。如果业务需要区分失败原因，可额外约定厂商自定义 ATT 应用错误码；若未约定，客户端统一按写失败处理即可。

### 5.3.3 推荐失败原因定义

| 失败原因 | 推荐自定义 ATT Error Code | 说明 |
|---------|---------------------------|------|
| 同步类型错误 | `0x80` | `Sync Type` 值无效 |
| 数量超限 | `0x81` | `Device Count > 8` 或 `= 0` |
| 名称格式错误 | `0x82` | 名称长度不符合（`1~32`）或名称数据越界 |
| 存储失败 | `0x83` | 设备持久化存储失败 |
| 通用错误 | `0x84` | 其他未知错误 |

> 上表为实现建议值，用于在 ATT Error Response 中区分业务失败原因；若设备端暂不实现细分错误码，可统一返回通用写失败。

---

# 附录 A：Android 客户端实现

以下代码为示意实现，省略了线程切换、业务回调和日志埋点，仅保留协议关键路径。

### 按 UUID 查找服务与特征

客户端不得保存或硬编码设备属性 handle。服务发现完成后，必须使用服务 UUID 和特征 UUID 查找 A003 写特征及 A003 结果 Notify 特征；设备可能在不同连接或不同固件版本中分配不同的 handle。

```kotlin
private val WIFI_CONFIG_SERVICE_UUID =
    UUID.fromString("0000FFE0-0000-1000-8000-00805F9B34FB")
private val A003_WRITE_UUID =
    UUID.fromString("0000FF03-0000-1000-8000-00805F9B34FB")
private val A004_WRITE_UUID =
    UUID.fromString("0000FF06-0000-1000-8000-00805F9B34FB")
private val A003_NOTIFY_UUID =
    UUID.fromString("0000FF07-0000-1000-8000-00805F9B34FB")
private val CCCD_UUID =
    UUID.fromString("00002902-0000-1000-8000-00805F9B34FB")

private lateinit var a003WriteChar: BluetoothGattCharacteristic
private lateinit var a004WriteChar: BluetoothGattCharacteristic
private lateinit var a003NotifyChar: BluetoothGattCharacteristic

private fun bindCharacteristics(gatt: BluetoothGatt) {
    val service = gatt.getService(WIFI_CONFIG_SERVICE_UUID)
        ?: error("Wi-Fi Config Service not found")
    a003WriteChar = service.getCharacteristic(A003_WRITE_UUID)
        ?: error("A003 write characteristic not found")
    a004WriteChar = service.getCharacteristic(A004_WRITE_UUID)
        ?: error("A004 write characteristic not found")
    a003NotifyChar = service.getCharacteristic(A003_NOTIFY_UUID)
        ?: error("A003 notify characteristic not found")
}
```

`bindCharacteristics` 应在 `onServicesDiscovered` 成功后调用；后续 API 调用使用上述特征对象，不能改为 `getCharacteristic(...)` 之外的固定 handle。

Notify 回调也必须按 UUID 过滤，只处理 A003 Notify 特征（`0xFF07`）发来的数据：

```kotlin
override fun onCharacteristicChanged(
    gatt: BluetoothGatt,
    characteristic: BluetoothGattCharacteristic,
    value: ByteArray
) {
    if (characteristic.uuid != A003_NOTIFY_UUID) return
    handleA003Notify(value)
}
```

### 串行队列

```kotlin
private val operationQueue = LinkedList<Runnable>()
private var isBusy = false

private fun executeNext() {
    if (isBusy || operationQueue.isEmpty()) return
    isBusy = true
    operationQueue.poll().run()
}

fun startWiFiScan(prefix: String? = null) {
    operationQueue.add { gatt.requestMtu(517) }
    // 该任务完成前不会执行下一个任务；A003 写入绝不能抢在订阅完成前执行。
    operationQueue.add { subscribeA003Notify() }
    operationQueue.add { writeWifiScanCommand(prefix) }
    executeNext()
}

private fun finishGattStep(step: String, status: Int) {
    isBusy = false
    if (status == BluetoothGatt.GATT_SUCCESS) {
        executeNext()
    } else {
        handleGattError(step, status)
    }
}

override fun onMtuChanged(..., status: Int) = finishGattStep("requestMtu", status)
override fun onDescriptorWrite(..., status: Int) = finishGattStep("writeDescriptor", status)
override fun onCharacteristicWrite(..., status: Int) = finishGattStep("writeCharacteristic", status)
```

### 订阅 Notify

```kotlin
private fun subscribeA003Notify() {
    // 本地注册和 CCCD 写入属于同一个队列任务。
    gatt.setCharacteristicNotification(a003NotifyChar, true)
    val descriptor = a003NotifyChar.getDescriptor(CCCD_UUID)
        ?: error("A003 CCCD not found")
    descriptor.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE  // 0x0100
    gatt.writeDescriptor(descriptor)
}
```

A003 写回调成功后，等待第一片 Notify；第一片应在 `Scan Time + 10 s` 内到达，后续分片建议使用 1 s 间隔超时。Notify 回调还必须校验 `characteristic.uuid == A003_NOTIFY_UUID`，避免把其他特征的数据误当作扫描结果。

### 写入 Wi-Fi 扫描指令

```kotlin
private fun writeWifiScanCommand(
    prefix: String?,
    scanTimeSeconds: Int = 2,
    fragmentSize: Int = 64
) {
    require(scanTimeSeconds in 1..60) { "Scan time out of range" }
    require(fragmentSize in 8..509) { "Fragment size out of range" }
    val prefixBytes = prefix?.toByteArray(Charsets.UTF_8) ?: ByteArray(0)
    require(prefixBytes.size <= 16) { "SSID prefix exceeds 16 bytes" }
    require(prefixBytes.none { it == 0.toByte() }) { "SSID prefix contains NUL" }

    val frame = ByteArray(24)
    "A003".toByteArray(Charsets.US_ASCII).copyInto(frame, 0)
    frame[4] = (scanTimeSeconds and 0xFF).toByte()
    frame[5] = ((scanTimeSeconds shr 8) and 0xFF).toByte()
    frame[6] = (fragmentSize and 0xFF).toByte()
    frame[7] = ((fragmentSize shr 8) and 0xFF).toByte()
    prefixBytes.copyInto(frame, 8)
    a003WriteChar.value = frame
    gatt.writeCharacteristic(a003WriteChar)
}

```

### 数据解析

```kotlin
data class A003Fragment(
    val status: Int,
    val index: Int,
    val count: Int,
    val totalSsidCount: Int,
    val totalPayloadLength: Int,
    val payloadLength: Int,
    val payload: ByteArray
)

fun parseA003Fragment(raw: ByteArray): A003Fragment {
    require(raw.size >= 15) { "A003 fragment too short" }
    require(String(raw, 0, 4, Charsets.US_ASCII) == "A003") { "Unknown command" }

    val payloadLength = readUint16LE(raw, 13)
    require(raw.size - 15 == payloadLength) { "Fragment payload length mismatch" }

    return A003Fragment(
        status = raw[4].toInt() and 0xFF,
        index = readUint16LE(raw, 5),
        count = readUint16LE(raw, 7),
        totalSsidCount = readUint16LE(raw, 9),
        totalPayloadLength = readUint16LE(raw, 11),
        payloadLength = payloadLength,
        payload = raw.copyOfRange(15, raw.size)
    )
}

fun parseWifiScanResult(fragments: List<A003Fragment>): List<String> {
    val ordered = fragments.sortedBy { it.index }
    require(ordered.map { it.index } == List(ordered.size) { it }) { "Fragment indexes are not continuous" }
    require(ordered.all { it.status == 0 }) { "Scan failed: ${ordered.first().status}" }
    require(ordered.map { it.count }.distinct().size == 1) { "Fragment count mismatch" }
    require(ordered.all { it.count == ordered.size }) { "Fragment count mismatch" }
    require(ordered.map { it.totalSsidCount }.distinct().size == 1) { "SSID count mismatch" }
    require(ordered.map { it.totalPayloadLength }.distinct().size == 1) { "Payload length mismatch" }

    val payload = ordered.flatMap { it.payload.toList() }
    require(payload.size == ordered.first().totalPayloadLength) { "Payload length mismatch" }

    val list = mutableListOf<String>()
    var idx = 0
    repeat(ordered.first().totalSsidCount) {
        require(idx < payload.size) { "Missing SSID length" }
        val len = payload[idx++]
        require(len in 1..32) { "SSID length out of bounds" }
        require(idx + len <= payload.size) { "SSID payload out of bounds" }
        list.add(String(payload.toByteArray(), idx, len, Charsets.UTF_8))
        idx += len
    }
    require(idx == payload.size) { "Unexpected trailing bytes" }
    return list
}

private fun readUint16LE(data: ByteArray, offset: Int): Int =
    (data[offset].toInt() and 0xFF) or ((data[offset + 1].toInt() and 0xFF) shl 8)
```

---

# 附录 B：Wi-Fi扫描设备端实现（C）

以下代码为示意实现，展示请求解析、按 Fragment Size 与 ATT MTU 计算实际分片长度、生成 SSID 条目流以及连续 Notify 的关键逻辑。`prepare_scan_results_by_rssi` 由平台实现：它过滤隐藏、空、非 UTF-8 或长度非法的 SSID，按 SSID 原始字节去重后按 RSSI 降序排列，并返回有效条目数。

```c
#define STATUS_SUCCESS              0x00
#define STATUS_WIFI_ERROR           0x01
#define STATUS_SCAN_TIMEOUT         0x02
#define STATUS_FRAGMENT_ERROR       0x03
#define STATUS_GENERAL_ERROR        0xFF
#define WIFI_SCAN_MAX_SSID_LEN      32
#define WIFI_SCAN_FRAGMENT_MAX      509
#define WIFI_SCAN_FRAGMENT_HEADER   15
#define WIFI_SCAN_PREFIX_FIELD_LEN  16
#define WIFI_SCAN_REQUEST_LEN       24

static uint8_t g_wifi_prefix[16];
static uint8_t g_wifi_prefix_len = 0;
static uint16_t g_wifi_scan_time_ms = 0;
static uint16_t g_wifi_fragment_size = 0;

static ble_characteristic_t *a003_notify_char;
static ble_characteristic_t *a003_write_char;

static void bind_wifi_scan_characteristics(ble_service_t *service) {
    a003_write_char = ble_service_get_characteristic(
        service, "0000FF03-0000-1000-8000-00805F9B34FB");
    a003_notify_char = ble_service_get_characteristic(
        service, "0000FF07-0000-1000-8000-00805F9B34FB");
}

static uint16_t read_u16_le(const uint8_t *data) {
    return (uint16_t)(data[0] | (data[1] << 8));
}

static void write_u16_le(uint8_t *data, uint16_t value) {
    data[0] = value & 0xFF;
    data[1] = (value >> 8) & 0xFF;
}

static void notify_a003_error(uint8_t status) {
    uint8_t frame[WIFI_SCAN_FRAGMENT_HEADER] = {'A', '0', '0', '3', status};
    write_u16_le(&frame[5], 0);  // Fragment Index
    write_u16_le(&frame[7], 1);  // Fragment Count
    write_u16_le(&frame[9], 0);  // Total SSID Count
    write_u16_le(&frame[11], 0); // Total Payload Length
    write_u16_le(&frame[13], 0); // Payload Length
    ble_gatts_notify(a003_notify_char, frame, sizeof(frame));
}

static uint8_t parse_wifi_scan_request(const uint8_t *data, uint16_t len) {
    if (len != WIFI_SCAN_REQUEST_LEN || memcmp(data, "A003", 4) != 0) return 0;

    uint16_t scan_time_seconds = read_u16_le(&data[4]);
    g_wifi_fragment_size = read_u16_le(&data[6]);
    if (scan_time_seconds < 1 || scan_time_seconds > 60) return 0;
    if (g_wifi_fragment_size < 8 || g_wifi_fragment_size > WIFI_SCAN_FRAGMENT_MAX) return 0;

    g_wifi_scan_time_ms = scan_time_seconds * 1000;

    const uint8_t *prefix_field = &data[8];
    g_wifi_prefix_len = 0;
    while (g_wifi_prefix_len < WIFI_SCAN_PREFIX_FIELD_LEN &&
           prefix_field[g_wifi_prefix_len] != 0x00) {
        g_wifi_prefix_len++;
    }
    if (g_wifi_prefix_len > 0 && !utf8_is_valid(prefix_field, g_wifi_prefix_len)) return 0;
    memcpy(g_wifi_prefix, prefix_field, g_wifi_prefix_len);
    return 1;
}

void on_write_wifi_scan(uint8_t *data, uint16_t len) {
    if (!parse_wifi_scan_request(data, len)) {
        ble_gatts_send_write_response(conn_handle, true);
        if (notify_enabled) notify_a003_error(STATUS_GENERAL_ERROR);
        return;
    }

    uint16_t att_mtu = ble_get_negotiated_mtu(conn_handle);
    uint16_t actual_fragment_size = g_wifi_fragment_size;
    if (att_mtu > 3 && att_mtu - 3 < actual_fragment_size) actual_fragment_size = att_mtu - 3;
    if (actual_fragment_size < WIFI_SCAN_FRAGMENT_HEADER) {
        ble_gatts_send_write_response(conn_handle, true);
        if (notify_enabled) notify_a003_error(STATUS_FRAGMENT_ERROR);
        return;
    }

    ble_gatts_send_write_response(conn_handle, true);
    wifi_scan_start_async(g_wifi_scan_time_ms, on_scan_done);
}

void on_scan_done(scan_result_t *list, uint8_t count, uint8_t status) {
    if (!notify_enabled) return;
    if (status != STATUS_SUCCESS) {
        notify_a003_error(status);
        return;
    }

    count = prepare_scan_results_by_rssi(list, count,
                                         g_wifi_prefix, g_wifi_prefix_len);

    uint8_t payload[count * (WIFI_SCAN_MAX_SSID_LEN + 1)];
    uint16_t payload_len = 0;
    for (uint8_t i = 0; i < count; i++) {
        payload[payload_len++] = list[i].ssid_len;
        memcpy(&payload[payload_len], list[i].ssid, list[i].ssid_len);
        payload_len += list[i].ssid_len;
    }

    uint16_t att_mtu = ble_get_negotiated_mtu(conn_handle);
    uint16_t p = g_wifi_fragment_size;
    if (att_mtu > 3 && att_mtu - 3 < p) p = att_mtu - 3;
    if (p > WIFI_SCAN_FRAGMENT_MAX) p = WIFI_SCAN_FRAGMENT_MAX;

    uint16_t capacity = p - WIFI_SCAN_FRAGMENT_HEADER;
    uint16_t fragment_count = 0;
    uint16_t chunk = 0;

    // 先计算分片边界：SSID 条目不允许跨分片。
    for (uint8_t i = 0; i < count; i++) {
        uint16_t entry_len = 1 + list[i].ssid_len;
        if (chunk + entry_len > capacity) {
            fragment_count++;
            chunk = 0;
        }
        chunk += entry_len;
    }
    if (chunk > 0 || fragment_count == 0) fragment_count++;

    uint8_t fragment[p];
    uint16_t offset = 0;
    for (uint16_t index = 0; index < fragment_count; index++) {
        uint16_t fragment_start = offset;
        uint16_t chunk = 0;
        while (offset < payload_len) {
            uint8_t ssid_len = payload[offset];
            uint16_t entry_len = 1 + ssid_len;
            if (chunk + entry_len > capacity) break;
            chunk += entry_len;
            offset += entry_len;
        }

        memcpy(fragment, "A003", 4);
        fragment[4] = STATUS_SUCCESS;
        write_u16_le(&fragment[5], index);
        write_u16_le(&fragment[7], fragment_count);
        write_u16_le(&fragment[9], count);
        write_u16_le(&fragment[11], payload_len);
        write_u16_le(&fragment[13], chunk);
        if (chunk > 0) {
            memcpy(&fragment[WIFI_SCAN_FRAGMENT_HEADER], &payload[fragment_start], chunk);
        }
        ble_gatts_notify(a003_notify_char, fragment,
                         WIFI_SCAN_FRAGMENT_HEADER + chunk);
    }
}
```

# 附录 C：蓝牙同步设备端实现（C）

以下代码为示意实现，重点展示协议字段校验、边界保护以及同步 Write Response / ATT Error Response 处理逻辑。

```c
#define MAX_SYNC_DEVICES  8
#define MAX_DEVICE_NAME_LEN 32
#define APP_ERR_SYNC_TYPE_INVALID  0x80
#define APP_ERR_DEVICE_COUNT_INVALID 0x81
#define APP_ERR_NAME_INVALID       0x82
#define APP_ERR_STORAGE_FAILED     0x83
#define APP_ERR_GENERAL            0x84

typedef struct {
    uint8_t name_len;
    uint8_t name[MAX_DEVICE_NAME_LEN];
} sync_device_t;

sync_device_t g_sync_devices[MAX_SYNC_DEVICES];
uint8_t g_sync_device_count = 0;
static ble_characteristic_t *a004_write_char;

static void bind_device_sync_characteristic(ble_service_t *service) {
    a004_write_char = ble_service_get_characteristic(
        service, "0000FF06-0000-1000-8000-00805F9B34FB");
}

static void send_sync_error(uint8_t att_error_code) {
    ble_gatts_send_error_response(conn_handle,
                                  ATT_OP_WRITE_REQ,
                                  a004_write_char,
                                  att_error_code);
}

void on_write_device_sync(uint8_t *data, uint16_t len) {
    if (len < 8) {
        send_sync_error(APP_ERR_GENERAL);
        return;
    }

    // 解析帧头
    if (memcmp(data, "A004", 4) != 0) {
        send_sync_error(APP_ERR_GENERAL);
        return;
    }

    uint8_t sync_type = data[4];
    if (sync_type != 0x01) {
        send_sync_error(APP_ERR_SYNC_TYPE_INVALID);
        return;
    }

    uint16_t total_len = data[5] | (data[6] << 8);
    if (len != total_len + 7) {
        send_sync_error(APP_ERR_GENERAL);
        return;
    }

    uint8_t device_count = data[7];
    if (device_count == 0 || device_count > MAX_SYNC_DEVICES) {
        send_sync_error(APP_ERR_DEVICE_COUNT_INVALID);
        return;
    }

    // 解析设备名称列表
    uint16_t idx = 8;
    g_sync_device_count = 0;

    for (int i = 0; i < device_count; i++) {
        if (idx >= len) {
            send_sync_error(APP_ERR_GENERAL);
            return;
        }

        uint8_t name_len = data[idx++];
        if (name_len == 0 || name_len > MAX_DEVICE_NAME_LEN) {
            send_sync_error(APP_ERR_NAME_INVALID);
            return;
        }

        if (idx + name_len > len) {
            send_sync_error(APP_ERR_NAME_INVALID);
            return;
        }

        g_sync_devices[i].name_len = name_len;
        memcpy(g_sync_devices[i].name, &data[idx], name_len);
        idx += name_len;
        g_sync_device_count++;
    }

    // 保存
    if (sync_device_save() != 0) {
        send_sync_error(APP_ERR_STORAGE_FAILED);
        return;
    }

    // 仅当业务处理全部成功后，才返回标准 Write Response。
    ble_gatts_send_write_response(conn_handle, true);
}

int sync_device_save(void) {
    // 保存到 NVS/Flash
    return 0;
}
```

---

**文档结束**
