// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "NetDeviceEnumerator.hpp"
#include "femtomega/FemtoMegaDeviceInfo.hpp"
#include "ego/EGODeviceInfo.hpp"
#include "ego/WristDeviceInfo.hpp"
#include "gemini330/G330DeviceInfo.hpp"
#include "lidar/LiDARDeviceInfo.hpp"
#include "gemini2/G2DeviceInfo.hpp"
#include "bootloader/BootDeviceInfo.hpp"
#include "SourcePortInfo.hpp"
#include "property/VendorPropertyAccessor.hpp"
#include "property/LiDARPropertyAccessor.hpp"
#include "property/InternalProperty.hpp"
#include "common/DevicePids.hpp"
#include "utils/Utils.hpp"
#if defined(BUILD_NET_PAL)
#include "ethernet/NetDataStreamPort.hpp"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>

namespace libobsensor {

namespace {

struct VendorNetDeviceIdentity {
    uint16_t    pid = 0;
    std::string mac;
};

bool isValidMac(const OBMacAddress &macAddress) {
    bool allZero = true;
    bool allFF   = true;

    for(const auto byte: macAddress.mac) {
        allZero &= (byte == 0x00);
        allFF &= (byte == 0xFF);
    }

    return !allZero && !allFF;
}

std::string formatMac(const OBMacAddress &macAddress) {
    char macString[18] = { 0 };
    std::snprintf(macString, sizeof(macString), "%02X:%02X:%02X:%02X:%02X:%02X", macAddress.mac[0], macAddress.mac[1], macAddress.mac[2],
                  macAddress.mac[3], macAddress.mac[4], macAddress.mac[5]);
    return macString;
}

void logNetDeviceEnumList(const char *tag, const DeviceEnumInfoList &deviceList) {
    LOG_DEBUG("[NetEnumDiag] {} count={}", tag, deviceList.size());

    std::map<std::string, size_t> uidCounts;
    std::map<std::string, size_t> snCounts;
    size_t                          index = 0;
    for(const auto &item: deviceList) {
        if(!item) {
            LOG_WARN("[NetEnumDiag] {}[{}] is null", tag, index++);
            continue;
        }

        uidCounts[item->getUid()]++;
        if(!item->getDeviceSn().empty()) {
            snCounts[item->getDeviceSn()]++;
        }

        std::string mac;
        std::string ip;
        const auto &ports = item->getSourcePortInfoList();
        if(!ports.empty()) {
            auto netPort = std::dynamic_pointer_cast<const NetSourcePortInfo>(ports.front());
            if(netPort) {
                mac = netPort->mac;
                ip  = netPort->address;
            }
        }

        LOG_DEBUG("[NetEnumDiag] {}[{}] name={}, pid=0x{:04X}, sn={}, uid={}, mac={}, ip={}, connection={}", tag, index++, item->getName(),
                  item->getPid(), item->getDeviceSn(), item->getUid(), mac, ip, item->getConnectionType());
    }

    for(const auto &entry: uidCounts) {
        if(entry.second > 1) {
            LOG_WARN("[NetEnumDiag] {} duplicate UID/MAC: uid={}, count={}", tag, entry.first, entry.second);
        }
    }
    for(const auto &entry: snCounts) {
        if(entry.second > 1) {
            LOG_WARN("[NetEnumDiag] {} duplicate SN: sn={}, count={}", tag, entry.first, entry.second);
        }
    }
}

// PID and MAC are queried through the same VendorPropertyAccessor so they use
// the same network source port and TCP connection context.
VendorNetDeviceIdentity getVendorNetDeviceIdentity(const std::shared_ptr<const NetSourcePortInfo> &info) {
    auto sourcePort = Platform::getInstance()->getSourcePort(info);
    auto accessor   = std::make_shared<VendorPropertyAccessor>(nullptr, sourcePort);

    OBPropertyValue pidValue{};
    pidValue.intValue = 0;
    accessor->getPropertyValue(OB_PROP_DEVICE_PID_INT, &pidValue);

    VendorNetDeviceIdentity identity;
    identity.pid = static_cast<uint16_t>(pidValue.intValue);
    if(identity.pid == 0) {
        return identity;
    }

    OBMacAddress                                      macAddress{};
    std::array<bool, sizeof(macAddress.mac)>          received{};
    bool                                              validSize = true;

    try {
        accessor->getRawData(OB_RAW_DATA_DEVICE_MAC, [&](OBDataTranState state, OBDataChunk *chunk) {
            if(state != DATA_TRAN_STAT_TRANSFERRING || chunk == nullptr) {
                return;
            }

            if(chunk->fullDataSize != sizeof(macAddress.mac) || chunk->offset > sizeof(macAddress.mac)
               || chunk->size > sizeof(macAddress.mac) - chunk->offset) {
                validSize = false;
                return;
            }

            std::memcpy(macAddress.mac + chunk->offset, chunk->data, chunk->size);
            for(uint32_t i = 0; i < chunk->size; ++i) {
                received[chunk->offset + i] = true;
            }
        });
    }
    catch(...) {
        LOG_WARN("Get device MAC failed with VendorPropertyAccessor! address:{}, port:{}", info->address, info->port);
        return identity;
    }

    const bool complete = std::all_of(received.begin(), received.end(), [](bool receivedByte) { return receivedByte; });
    if(!validSize || !complete || !isValidMac(macAddress)) {
        LOG_WARN("Invalid device MAC data! address:{}, port:{}", info->address, info->port);
        return identity;
    }

    identity.mac = formatMac(macAddress);
    return identity;
}

}  // namespace

NetDeviceEnumerator::NetDeviceEnumerator(DeviceChangedCallback callback, std::shared_ptr<DeviceActivityManager> deviceActivityManager)
    : platform_(Platform::getInstance()), deviceActivityManager_(deviceActivityManager) {
    setDeviceChangedCallback(callback);
    deviceInfoList_ = queryDeviceList();
    logNetDeviceEnumList("initial deviceInfoList", deviceInfoList_);
    if(!deviceInfoList_.empty()) {
        LOG_DEBUG("Current net device list: ({})", deviceInfoList_.size());
        for(auto &&item: deviceInfoList_) {
            auto firstPortInfo = item->getSourcePortInfoList().front();
            auto info          = std::dynamic_pointer_cast<const NetSourcePortInfo>(firstPortInfo);
            LOG_DEBUG("  - Name: {}, PID: 0x{:04X}, SN/ID: {}, MAC:{}, IP:{}", item->getName(), item->getPid(), item->getDeviceSn(), info->mac, info->address);
        }
    }
    else {
        LOG_DEBUG("No net device found!");
    }

    deviceWatcher_ = platform_->createNetDeviceWatcher();
    deviceWatcher_->start([this](OBDeviceChangedType changedType, std::string url) { return onPlatformDeviceChanged(changedType, url); });
}

NetDeviceEnumerator::~NetDeviceEnumerator() noexcept {
    stop();
    deviceWatcher_.reset();
    platform_.reset();
}

void NetDeviceEnumerator::stop() {
    if(deviceWatcher_) {
        deviceWatcher_->stop();
    }

    std::unique_lock<std::mutex> lock(deviceChangedCallbackMutex_);
    if(devEnumChangedCallbackThread_.joinable()) {
        devEnumChangedCallbackThread_.join();
    }
}

DeviceEnumInfoList NetDeviceEnumerator::queryDeviceList() {
    auto portInfoList = platform_->queryNetSourcePort();

    if(portInfoList.empty()) {
        LOG_DEBUG("No net source port found!");
        return {};
    }

    LOG_DEBUG("Current net source port list:");
    for(const auto &portInfo: portInfoList) {
        auto info = std::dynamic_pointer_cast<const NetSourcePortInfo>(portInfo);
        // Informational only: devices with pid=0 are not filtered here
        LOG_DEBUG(" - mac: {}, ip: {}, port: {}, sn: {}, pid: 0x{:04X}", info->mac, info->address, info->port, info->serialNumber, info->pid);
    }
    // Filter the device info list here
    auto deviceInfoList = deviceInfoMatch(portInfoList);
    logNetDeviceEnumList("queryDeviceList result", deviceInfoList);
    return deviceInfoList;
}

uint16_t NetDeviceEnumerator::getDevicePid(std::shared_ptr<const NetSourcePortInfo> info, uint16_t defaultPid, bool tryCamera, bool tryLiDAR) {
    if(info == nullptr) {
        return 0;
    }

    // check if camera device
    if(tryCamera) {
        BEGIN_TRY_EXECUTE({
            OBPropertyValue value;
            value.intValue = 0;

            auto port         = Platform::getInstance()->getSourcePort(info);
            auto propAccessor = std::make_shared<VendorPropertyAccessor>(nullptr, port);
            propAccessor->getPropertyValue(OB_PROP_DEVICE_PID_INT, &value);
            return static_cast<uint16_t>(value.intValue);
        })
        CATCH_EXCEPTION_AND_EXECUTE({ LOG_WARN("Get device pid failed with VendorPropertyAccessor! address:{}, port:{}", info->address, info->port); });
    }

    // check if is LiDAR device
    if(tryLiDAR) {
        BEGIN_TRY_EXECUTE({
            OBPropertyValue value;
            value.intValue = 0;

            auto port         = Platform::getInstance()->getSourcePort(info);
            auto propAccessor = std::make_shared<LiDARPropertyAccessor>(nullptr, port);
            propAccessor->getPropertyValue(OB_PROP_DEVICE_PID_INT, &value);
            return static_cast<uint16_t>(value.intValue);
        })
        CATCH_EXCEPTION_AND_EXECUTE({ LOG_WARN("Get device pid failed with LiDARPropertyAccessor! address:{}, port:{}", info->address, info->port); });
    }

    if(defaultPid != 0) {
        LOG_WARN("Use default pid({}) for Net Device! address:{}, port:{}", defaultPid, info->address, info->port);
    }
    return defaultPid;
}

DeviceEnumInfoList NetDeviceEnumerator::getDeviceInfoList() {
    std::unique_lock<std::recursive_mutex> lock(deviceInfoListMutex_);
    return deviceInfoList_;
}

DeviceEnumInfoList NetDeviceEnumerator::deviceInfoMatch(const SourcePortInfoList infoList) {
    DeviceEnumInfoList deviceInfoList;

    auto megaDevices = FemtoMegaDeviceInfo::pickNetDevices(infoList);
    deviceInfoList.insert(deviceInfoList.end(), megaDevices.begin(), megaDevices.end());

    auto egoDevices = EGODeviceInfo::pickNetDevices(infoList);
    deviceInfoList.insert(deviceInfoList.end(), egoDevices.begin(), egoDevices.end());

    auto wristDevices = WristDeviceInfo::pickNetDevices(infoList);
    deviceInfoList.insert(deviceInfoList.end(), wristDevices.begin(), wristDevices.end());

    auto dev330Devices = G330DeviceInfo::pickNetDevices(infoList);
    deviceInfoList.insert(deviceInfoList.end(), dev330Devices.begin(), dev330Devices.end());

    auto g2Devices = G2DeviceInfo::pickNetDevices(infoList);
    deviceInfoList.insert(deviceInfoList.end(), g2Devices.begin(), g2Devices.end());

    auto lidarDevices = LiDARDeviceInfo::pickNetDevices(infoList);
    deviceInfoList.insert(deviceInfoList.end(), lidarDevices.begin(), lidarDevices.end());

    auto bootDevices = BootDeviceInfo::pickNetDevices(infoList);
    deviceInfoList.insert(deviceInfoList.end(), bootDevices.begin(), bootDevices.end());

    return deviceInfoList;
}

void NetDeviceEnumerator::setDeviceChangedCallback(DeviceChangedCallback callback) {
    std::unique_lock<std::mutex> lock(deviceChangedCallbackMutex_);
    deviceChangedCallback_ = [callback, this](DeviceEnumInfoList removed, DeviceEnumInfoList added) {
        logNetDeviceEnumList("callback removed", removed);
        logNetDeviceEnumList("callback added", added);
        LOG_DEBUG("[NetEnumDiag] dispatch device changed callback: removed={}, added={}", removed.size(), added.size());
        if(devEnumChangedCallbackThread_.joinable()) {
            devEnumChangedCallbackThread_.join();
        }
        devEnumChangedCallbackThread_ = std::thread(callback, removed, added);
    };
}

bool NetDeviceEnumerator::checkDeviceActivity(std::shared_ptr<const IDeviceEnumInfo> dev, std::shared_ptr<const NetSourcePortInfo> info) {
    if(deviceActivityManager_ == nullptr) {
        LOG_DEBUG("The device activity manager is nullptr");
        return false;
    }

    // check the last active of the device
    std::string   mac           = info ? info->mac : "unknown";
    std::string   ip            = info ? info->address : "unknown";
    auto          elapsed       = deviceActivityManager_->getElapsedSinceLastActive(dev->getUid());
    const int64_t timeThreshold = 2000;  // 2s
    if(elapsed < 0) {
        LOG_DEBUG("Can't find activity of the device, it might be offline. Name: {}, PID: 0x{:04X}, SN/ID: {}, MAC: {}, IP: {}", dev->getName(), dev->getPid(),
                  dev->getDeviceSn(), mac, ip);
        return false;
    }
    else if(elapsed <= timeThreshold) {
        // If the device is active within the allowed elapsed time threshold, consider it online
        LOG_DEBUG("The device responded {} ms ago and is considered online. Name: {}, PID: 0x{:04X}, SN/ID: {}, MAC: {}, IP: {}", elapsed, dev->getName(),
                  dev->getPid(), dev->getDeviceSn(), mac, ip);
        return true;
    }
    else {
        LOG_DEBUG("The device responded {} ms ago, it might be offline. Name: {}, PID: 0x{:04X}, SN/ID: {}, MAC: {}, IP: {}", elapsed, dev->getName(),
                  dev->getPid(), dev->getDeviceSn(), mac, ip);
        return false;
    }
}

bool NetDeviceEnumerator::handleDeviceRemoved(std::string devUid) {
    // remove: handle only the current device
    DeviceEnumInfoList                     removedDevs;
    std::shared_ptr<const IDeviceEnumInfo> removedDevice;
    // get removed device info
    {
        std::unique_lock<std::recursive_mutex> lock(deviceInfoListMutex_);
        for(auto &&item: deviceInfoList_) {
            if(item->getUid() == devUid) {
                removedDevice = item;
                break;
            }
        }
    }
    if(removedDevice == nullptr) {
        LOG_DEBUG("NetDeviceEnumerator::onPlatformDeviceChanged: can't find device from current device info list. devUid: {}", devUid);
        return true;
    }

    LOG_DEBUG("Net device list changed!");
    auto firstPortInfo = removedDevice->getSourcePortInfoList().front();
    auto info          = std::dynamic_pointer_cast<const NetSourcePortInfo>(firstPortInfo);

    do {
        if(skipOfflineVerification_.load()) {
            // skip offline verification
            break;
        }

        // 1. Check if device IP is changed
        auto portInfoList = platform_->queryNetSourcePort();
        auto it           = std::find_if(portInfoList.begin(), portInfoList.end(), [&](const std::shared_ptr<const SourcePortInfo> &portInfo) {
            auto netPortInfo = std::dynamic_pointer_cast<const NetSourcePortInfo>(portInfo);
            return netPortInfo && info->mac == netPortInfo->mac && info->address != netPortInfo->address;
        });
        if(it != portInfoList.end()) {
            // IP changed, skip offline verification
            LOG_DEBUG("The device IP changed, consider it as offline. Name: {}, PID: 0x{:04X}, SN/ID: {}, MAC:{}, IP:{}", removedDevice->getName(),
                      removedDevice->getPid(), removedDevice->getDeviceSn(), info->mac, info->address);
            break;
        }

        // 2. Check if device local IP is changed
        it = std::find_if(portInfoList.begin(), portInfoList.end(), [&](const std::shared_ptr<const SourcePortInfo> &portInfo) {
            auto netPortInfo = std::dynamic_pointer_cast<const NetSourcePortInfo>(portInfo);
            return netPortInfo && info->mac == netPortInfo->mac && info->address == netPortInfo->address && info->localAddress != netPortInfo->localAddress;
        });
        if(it != portInfoList.end()) {
            // Local IP changed
            auto netPortInfo = std::dynamic_pointer_cast<const NetSourcePortInfo>(*it);
            if(netPortInfo && utils::isSameSubnet(netPortInfo->localAddress, netPortInfo->address, netPortInfo->localSubnetLength)) {
                // The new device is in the same subnet, skip offline verification
                LOG_DEBUG("The device local IP changed, consider it as offline. Name: {}, PID: 0x{:04X}, SN/ID: {}, MAC:{}, IP:{}", removedDevice->getName(),
                          removedDevice->getPid(), removedDevice->getDeviceSn(), info->mac, info->address);
                break;
            }
        }

        // 3. Continue offline verification: reboot
        if(deviceActivityManager_ && deviceActivityManager_->hasDeviceRebooted(removedDevice->getUid())) {
            LOG_DEBUG("The device has reboot, consider it as offline. Name: {}, PID: 0x{:04X}, SN/ID: {}, MAC:{}, IP:{}", removedDevice->getName(),
                      removedDevice->getPid(), removedDevice->getDeviceSn(), info->mac, info->address);
            break;
        }

        // We assume the device has gone offline and perform extra verification
        // 4. Check the last active of the device
        if(checkDeviceActivity(removedDevice, info)) {
            // If the device is active within the allowed elapsed time threshold, consider it online
            return false;
        }

        // 5. Continue device check via PID acquisition to confirm online status
        // TODO: Busy devices may be misjudged as offline due to temporary unresponsiveness
        bool isLiDAR = isDeviceInOrbbecSeries(LiDARDevPids, info->vid, info->pid);
        auto devPid  = getDevicePid(info, 0, !isLiDAR, isLiDAR);
        if(devPid == 0) {
            // check device activity again
            if(checkDeviceActivity(removedDevice, info)) {
                // If the device is active within the allowed elapsed time threshold, consider it online
                return false;
            }
        }
        else {
            // device is still online
            LOG_DEBUG("Got device PID successfully, consider it online: name: {}, PID: 0x{:04X}, SN/ID: {}, MAC:{}, IP:{}", removedDevice->getName(),
                      removedDevice->getPid(), removedDevice->getDeviceSn(), info->mac, info->address);
            return false;
        }
    } while(false);

    // device has gone offline
    removedDevs.push_back(removedDevice);
    LOG_WARN("1 net device removed:");
    LOG_WARN("  - Name: {}, PID: 0x{:04X}, SN/ID: {}, MAC:{}, IP:{}", removedDevice->getName(), removedDevice->getPid(), removedDevice->getDeviceSn(),
             info->mac, info->address);
    // remove activity record
    if(deviceActivityManager_) {
        deviceActivityManager_->removeActivity(removedDevice->getUid());
    }
    // printf current device list
    size_t currentDeviceCount = 0;
    {
        std::unique_lock<std::recursive_mutex> lock(deviceInfoListMutex_);
        LOG_DEBUG("Current net device list: ({})", deviceInfoList_.size());
        for(auto it = deviceInfoList_.begin(); it != deviceInfoList_.end();) {
            if((*it)->getUid() == devUid) {
                it = deviceInfoList_.erase(it);
            }
            else {
                auto &item    = *it;
                firstPortInfo = item->getSourcePortInfoList().front();
                info          = std::dynamic_pointer_cast<const NetSourcePortInfo>(firstPortInfo);
                LOG_DEBUG("  - Name: {}, PID: 0x{:04X}, SN/ID: {}, MAC:{}, IP:{}", item->getName(), item->getPid(), item->getDeviceSn(), info->mac,
                          info->address);
                ++it;
            }
        }
        currentDeviceCount = deviceInfoList_.size();
    }
    // callback
    std::unique_lock<std::mutex> lock(deviceChangedCallbackMutex_);
    if(deviceChangedCallback_) {
        LOG_DEBUG("[NetEnumDiag] removed callback source: devUid={}, removedCount={}, currentCount={}", devUid, removedDevs.size(), currentDeviceCount);
        deviceChangedCallback_(removedDevs, {});
    }
    return true;
}

bool NetDeviceEnumerator::handleDeviceArrival(std::string devUid) {
    utils::unusedVar(devUid);

    // arrival: handle all arrival devices
    DeviceEnumInfoList addedDevs;
    DeviceEnumInfoList currentDeviceInfoList;
    {
        auto                                   devices = queryDeviceList();
        std::unique_lock<std::recursive_mutex> lock(deviceInfoListMutex_);
        addedDevs = utils::subtract_sets(devices, deviceInfoList_);
        if(!addedDevs.empty()) {
            // update device list
            deviceInfoList_.insert(deviceInfoList_.end(), addedDevs.begin(), addedDevs.end());
        }
        currentDeviceInfoList = deviceInfoList_;
    }
    if(!addedDevs.empty()) {
        LOG_DEBUG("Net device list changed!");
        for(auto &&item: addedDevs) {
            auto firstPortInfo = item->getSourcePortInfoList().front();
            auto info          = std::dynamic_pointer_cast<const NetSourcePortInfo>(firstPortInfo);
            LOG_DEBUG("  - Name: {}, PID: 0x{:04X}, SN/ID: {}, MAC:{}, IP:{}", item->getName(), item->getPid(), item->getDeviceSn(), info->mac, info->address);
        }
    }

    // printf current device list
    {
        std::unique_lock<std::recursive_mutex> lock(deviceInfoListMutex_);
        LOG_DEBUG("Current net device list: ({})", deviceInfoList_.size());
        for(auto &&item: deviceInfoList_) {
            auto firstPortInfo = item->getSourcePortInfoList().front();
            auto info          = std::dynamic_pointer_cast<const NetSourcePortInfo>(firstPortInfo);
            LOG_DEBUG("  - Name: {}, PID: 0x{:04X}, SN/ID: {}, MAC:{}, IP:{}", item->getName(), item->getPid(), item->getDeviceSn(), info->mac, info->address);
        }
    }
    // callback
    std::unique_lock<std::mutex> lock(deviceChangedCallbackMutex_);
    if(deviceChangedCallback_ && !addedDevs.empty()) {
        logNetDeviceEnumList("arrival current deviceInfoList", currentDeviceInfoList);
        LOG_DEBUG("[NetEnumDiag] arrival callback source: devUid={}, addedCount={}, currentCount={}", devUid, addedDevs.size(), currentDeviceInfoList.size());
        deviceChangedCallback_({}, addedDevs);
    }
    return true;
}

bool NetDeviceEnumerator::onPlatformDeviceChanged(OBDeviceChangedType changeType, std::string devUid) {
    LOG_DEBUG("NetDeviceEnumerator::onPlatformDeviceChanged: changeType: {}, devUid: {}", static_cast<uint32_t>(changeType), devUid);

    utils::unusedVar(changeType);
    utils::unusedVar(devUid);

    if(changeType == OB_DEVICE_REMOVED) {
        return handleDeviceRemoved(devUid);
    }
    else if(changeType == OB_DEVICE_ARRIVAL) {
        return handleDeviceArrival(devUid);
    }
    else {
        return false;
    }
}

std::shared_ptr<const IDeviceEnumInfo> NetDeviceEnumerator::queryNetDevice(std::string address, uint16_t port) {
    auto info                       = std::make_shared<NetSourcePortInfo>(SOURCE_PORT_NET_VENDOR);
    info->netInterfaceName          = "Unknown";
    info->localMac                  = "Unknown";
    info->localAddress              = "Unknown";
    info->address                   = address;
    info->port                      = port;
    info->mac                       = address + ":" + std::to_string(port);
    info->serialNumber              = "Unknown";
    constexpr int kPidQueryAttempts = 3;
    info->pid                       = 0;
    for(int attempt = 1; attempt <= kPidQueryAttempts; ++attempt) {
        bool vendorPidRequestSucceeded = false;
        try {
            // PID and MAC are queried with the same VendorPropertyAccessor.
            auto identity = getVendorNetDeviceIdentity(info);
            vendorPidRequestSucceeded = true;
            info->pid                 = identity.pid;

            // Keep address:port as the fallback UID when the device does not
            // support OB_RAW_DATA_DEVICE_MAC or the MAC query fails.
            if(!identity.mac.empty()) {
                info->mac = identity.mac;
                LOG_DEBUG("Get device MAC successfully: {}, address:{}, port:{}", info->mac, address, port);
            }
        }
        catch(...) {
            LOG_WARN("Get device pid failed with VendorPropertyAccessor! address:{}, port:{}", address, port);
        }

        if(info->pid != 0) {
            break;
        }

        // Preserve the existing fallback order: only try LiDAR when the
        // VendorPropertyAccessor PID request itself failed.
        if(!vendorPidRequestSucceeded) {
            info->pid = NetDeviceEnumerator::getDevicePid(info, 0, false, true);
            if(info->pid != 0) {
                break;
            }
        }

        LOG_WARN("Failed to get real PID, attempt {}/{}. address:{}, port:{}", attempt, kPidQueryAttempts, address, port);
        if(attempt < kPidQueryAttempts) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    if(info->pid == 0) {
        THROW_IO_EXCEPTION("Failed to get device PID after " + std::to_string(kPidQueryAttempts) + " attempts. address:" + address + ", port:"
                           + std::to_string(port));
    }
    info->vid = ORBBEC_DEVICE_VID;

    if(isDeviceInContainer(G335LeDevPids, info->vid, info->pid)) {
        THROW_INVALID_DATA_EXCEPTION("G335Le device detected but not supported: " + address + ":" + std::to_string(port));
    }

    auto deviceEnumInfoList = deviceInfoMatch({ info });
    if(deviceEnumInfoList.empty()) {
        THROW_INVALID_DATA_EXCEPTION("No supported device found for address: " + address + ":" + std::to_string(port));
    }

    return deviceEnumInfoList.front();
}

void NetDeviceEnumerator::setGvcpPortscheme(OBGvcpPortScheme scheme) {
    auto current = platform_->getGvcpPortscheme();
    if(current != scheme) {
        skipOfflineVerification_.store(true);
        platform_->setGvcpPortscheme(scheme);
        skipOfflineVerification_.store(false);
    }
}

OBGvcpPortScheme NetDeviceEnumerator::getGvcpPortscheme() const {
    return platform_->getGvcpPortscheme();
}

bool NetDeviceEnumerator::forceIpConfig(std::string deviceUid, const OBNetIpConfig &config) {
    skipOfflineVerification_.store(true);
    auto result = platform_->forceIpConfig(deviceUid, config);
    skipOfflineVerification_.store(false);
    return result;
}

bool NetDeviceEnumerator::sendActionCommand(uint32_t deviceKey, uint32_t groupKey, uint32_t groupMask, const std::string &destIp, uint64_t scheduledTime) {
    return platform_->sendActionCommand(deviceKey, groupKey, groupMask, destIp, scheduledTime);
}

void NetDeviceEnumerator::triggerDeviceOffline(std::string deviceUid, bool requery) {
    skipOfflineVerification_.store(true);
    platform_->triggerDeviceOffline(deviceUid, requery);
    skipOfflineVerification_.store(false);
}

}  // namespace libobsensor
