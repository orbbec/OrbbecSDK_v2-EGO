# WristCam 固件升级流程（客户场景模拟）

本文档给出一个面向客户现场的 WristCam 升级流程，顺序为：

1. 先调用 `DeviceInfo` 获取当前 firmware version 并判断是否需要升级
2. 再调用复位指令 `OB_PROP_BOOT_INTO_RECOVERY_MODE_BOOL`，让设备进入 Uboot 升级态
3. 最后执行 firmware upgrade，并确认结果

## 1. 典型客户场景

客户在工位上连接一台 WristCam，希望一键升级到目标版本（例如 `2.4.10`）。

- 设备可能是旧版本，需要升级
- 设备也可能已是目标版本，应跳过升级
- 升级过程中会发生断连/重连（正常现象）

## 2. 前置条件

- 已正确安装 OpenOrbbecSDK
- 已拿到与 WristCam 型号匹配的固件文件（如 `WristCam_v2.4.10.bin`）
- 升级期间保持 USB 供电稳定，不要拔线
- 升级前确保设备未在推流（避免升级接口报序列错误）

## 3. 流程总览

```mermaid
flowchart TD
    A[连接 WristCam] --> B[读取 DeviceInfo]
    B --> C{当前版本 < 目标版本?}
    C -- 否 --> D[记录: 已是最新版本, 结束]
    C -- 是 --> E[下发 OB_PROP_BOOT_INTO_RECOVERY_MODE_BOOL]
    E --> F[设备进入 Uboot 并重连]
    F --> G[调用 updateFirmware]
    G --> H{升级状态=STAT_DONE?}
    H -- 否 --> I[记录失败并提示重试]
    H -- 是 --> J[再次重启并回连]
    J --> K[读取 DeviceInfo 校验版本]
    K --> L[升级成功]
```

## 4. 详细步骤

### 步骤 1：读取 DeviceInfo，判断版本

核心调用：

- `device->getDeviceInfo()`
- `deviceInfo->getFirmwareVersion()`

判断建议：

- 当 `currentVersion == targetVersion`：直接返回成功（无需升级）
- 当 `currentVersion < targetVersion`：进入升级流程
- 当 `currentVersion > targetVersion`：默认禁止降级（可按项目策略放开）

> 版本比较建议使用语义化比较（按数字段比较），不要直接按字符串字典序比较。

### 步骤 2：下发复位指令进入 Uboot 态

核心调用：

- `device->setBoolProperty(OB_PROP_BOOT_INTO_RECOVERY_MODE_BOOL, true)`
- （可选）`device->reboot()`，用于触发立即重启生效

该属性用于告诉设备“下次启动进入 Recovery/Uboot 模式”。
在客户场景中一般会紧接一次重启，使其立即进入 Uboot。执行后设备会短暂离线并重新枚举。

客户场景下建议：

- 使用设备变更回调监听重连
- 按 SN 重新获取设备句柄
- 可通过 `OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL` 确认已进入恢复模式
- 设定超时（例如 30 秒），超时则给出明确错误提示

> 不同硬件批次对 Boot 枚举名称可能不同，可优先以 SN/VID/PID + 可升级能力判断，不建议只靠字符串名称匹配。

### 步骤 3：执行 firmware upgrade

核心调用：

- `device->updateFirmware(firmwarePath.c_str(), callback, /*async=*/false)`

在回调中关注：

- `STAT_VERIFY_IMAGE`：镜像校验中
- `STAT_FILE_TRANSFER` / `STAT_IN_PROGRESS`：传输与烧录中
- `STAT_DONE`：升级完成
- `STAT_DONE_REBOOT_AND_REUPDATE`：需要重启并二次升级
- `ERR_*`：升级失败（镜像不匹配、设备不支持、传输失败等）

升级成功后建议执行：

1. 再次重启设备
2. 重新连接并读取 `getFirmwareVersion()`
3. 版本与目标一致才判定最终成功

## 5. C++ 参考代码（客户流程骨架）

```cpp
#include <libobsensor/ObSensor.hpp>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>

static int compareVersion(const std::string &a, const std::string &b) {
    auto parse = [](const std::string &v) {
        std::vector<int> out;
        std::string num;
        for(char c : v) {
            if(c == '.') {
                out.push_back(num.empty() ? 0 : std::stoi(num));
                num.clear();
            } else if(c >= '0' && c <= '9') {
                num.push_back(c);
            }
        }
        out.push_back(num.empty() ? 0 : std::stoi(num));
        return out;
    };

    auto va = parse(a);
    auto vb = parse(b);
    size_t n = std::max(va.size(), vb.size());
    va.resize(n, 0);
    vb.resize(n, 0);

    for(size_t i = 0; i < n; ++i) {
        if(va[i] < vb[i]) return -1;
        if(va[i] > vb[i]) return 1;
    }
    return 0;
}

int main() {
    const std::string targetVersion = "2.4.10";
    const std::string firmwarePath  = "WristCam_v2.4.10.bin";

    auto ctx = std::make_shared<ob::Context>();
    auto list = ctx->queryDeviceList();
    if(list->getCount() == 0) {
        std::cerr << "No WristCam connected." << std::endl;
        return -1;
    }

    auto device = list->getDevice(0);
    auto info = device->getDeviceInfo();
    std::string sn = info->getSerialNumber();
    std::string currentVersion = info->getFirmwareVersion();

    std::cout << "SN=" << sn << ", current fw=" << currentVersion
              << ", target fw=" << targetVersion << std::endl;

    // 1) 判断版本
    int cmp = compareVersion(currentVersion, targetVersion);
    if(cmp == 0) {
        std::cout << "Already latest. Skip." << std::endl;
        return 0;
    }
    if(cmp > 0) {
        std::cerr << "Current version is newer than target. Downgrade blocked." << std::endl;
        return -2;
    }

    // 2) 复位进 Uboot 升级态：先写 Recovery 属性，再触发重启
    if(!device->isPropertySupported(OB_PROP_BOOT_INTO_RECOVERY_MODE_BOOL, OB_PERMISSION_WRITE)) {
        std::cerr << "Device does not support recovery boot property." << std::endl;
        return -3;
    }

    device->setBoolProperty(OB_PROP_BOOT_INTO_RECOVERY_MODE_BOOL, true);
    device->reboot();
    device.reset();

    std::this_thread::sleep_for(std::chrono::seconds(3));

    // 简化示例：轮询重连；量产建议改为 device changed callback + 超时控制
    std::shared_ptr<ob::Device> reconnected;
    for(int i = 0; i < 30; ++i) {
        auto dl = ctx->queryDeviceList();
        try {
            reconnected = dl->getDeviceBySN(sn.c_str());
            if(reconnected) break;
        } catch(...) {}
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    if(!reconnected) {
        std::cerr << "Device reconnect timeout after reboot." << std::endl;
        return -4;
    }

    if(reconnected->isPropertySupported(OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL, OB_PERMISSION_READ)) {
        bool inRecovery = reconnected->getBoolProperty(OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL);
        if(!inRecovery) {
            std::cerr << "Device is not in Uboot/Recovery mode." << std::endl;
            return -5;
        }
    }

    // 3) 固件升级
    bool ok = false;
    reconnected->updateFirmware(
        firmwarePath.c_str(),
        [&](OBFwUpdateState state, const char *msg, uint8_t percent) {
            std::cout << "[FW] state=" << static_cast<int>(state)
                      << ", progress=" << static_cast<int>(percent)
                      << "%, msg=" << (msg ? msg : "") << std::endl;

            if(state == STAT_DONE) {
                ok = true;
            }
        },
        false);

    if(!ok) {
        std::cerr << "Firmware upgrade not finished successfully." << std::endl;
        return -6;
    }

    // 升级完成后重启并校验版本
    reconnected->reboot();
    std::cout << "Upgrade done. Please reconnect and verify firmware version." << std::endl;
    return 0;
}
```


