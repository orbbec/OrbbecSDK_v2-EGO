// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "DeviceManager.hpp"
#include "utils/Utils.hpp"
#include "IDeviceClockSynchronizer.hpp"
#include "IDeviceActivityRecorder.hpp"
#include "IFrameTimestamp.hpp"
#include "DeviceBase.hpp"
#include "IDeviceSyncConfigurator.hpp"
#include "component/syncconfig/DeviceSyncConfigurator.hpp"

#if defined(BUILD_USB_PAL)
#include "UsbDeviceEnumerator.hpp"
#endif

#if defined(BUILD_NET_PAL)
#include "NetDeviceEnumerator.hpp"
#include "ethernet/EthernetPal.hpp"
#include <exception>
#endif

namespace libobsensor {

namespace {

std::shared_ptr<const NetSourcePortInfo> findNetControlPort(const IDeviceEnumInfo &info) {
    for(const auto &port: info.getSourcePortInfoList()) {
        if(port && port->portType == SOURCE_PORT_NET_VENDOR) {
            return std::dynamic_pointer_cast<const NetSourcePortInfo>(port);
        }
    }
    return nullptr;
}

#if defined(BUILD_NET_PAL)
enum class EndpointIdentity { SameDevice, DifferentDevice, Unconfirmed };

bool hasValidEndpoint(const NetSourcePortInfo &port) {
    return !port.address.empty() && port.address != "0.0.0.0" && port.port != 0;
}

std::string getKnownMac(const NetSourcePortInfo &port) {
    auto mac = utils::string::toUpper(port.mac);
    // Missing MACs can be reported as a placeholder or the IP:port fallback.
    if(mac.size() != 17 || mac == "00:00:00:00:00:00" || mac == "FF:FF:FF:FF:FF:FF") {
        return {};
    }
    for(size_t i = 0; i < mac.size(); ++i) {
        if(i % 3 == 2 ? mac[i] != ':' : std::string("0123456789ABCDEF").find(mac[i]) == std::string::npos) {
            return {};
        }
    }
    return mac;
}

EndpointIdentity probeConnectedEndpoint(const IDeviceEnumInfo &expected, const NetSourcePortInfo &endpoint) {
    const auto expectedMac = getKnownMac(endpoint);
    constexpr int maxAttempts = 2;
    for(int attempt = 1; attempt <= maxAttempts; ++attempt) {
        try {
            const auto current = NetDeviceEnumerator::queryNetDevice(endpoint.address, endpoint.port);
            const auto currentPort = current ? findNetControlPort(*current) : nullptr;
            const auto currentMac = currentPort ? getKnownMac(*currentPort) : std::string{};
            const bool pidKnown = current && current->getPid() != 0 && expected.getPid() != 0;
            const bool macKnown = !currentMac.empty() && !expectedMac.empty();

            if((pidKnown && current->getPid() != expected.getPid()) || (macKnown && currentMac != expectedMac)) {
                return EndpointIdentity::DifferentDevice;
            }
            if(pidKnown && macKnown) {
                return EndpointIdentity::SameDevice;
            }
        }
        catch(const std::exception &e) {
            LOG_DEBUG("Device identity probe {}/{} failed: ip={}, port={}, error={}", attempt, maxAttempts, endpoint.address, endpoint.port, e.what());
        }
        if(attempt < maxAttempts) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
    return EndpointIdentity::Unconfirmed;
}
#endif

}  // namespace

void printDeviceList(std::string title, const DeviceEnumInfoList &deviceList) {
    LOG_INFO(title + ": ({})", deviceList.size());
    for(auto &deviceInfo: deviceList) {
        if(deviceInfo->getConnectionType() == "Ethernet") {
            auto netPortInfo = std::dynamic_pointer_cast<const NetSourcePortInfo>(deviceInfo->getSourcePortInfoList().front());
            LOG_INFO("\t- Name: {0}, PID: 0x{1:04x}, SN/ID: {2}, Connection: {3}, MAC:{4}, ip:{5}", deviceInfo->getName(), deviceInfo->getPid(),
                     deviceInfo->getDeviceSn(), deviceInfo->getConnectionType(), netPortInfo->mac, netPortInfo->address);
        }
        else {
            LOG_INFO("\t- Name: {0}, PID: 0x{1:04x}, SN/ID: {2}, Connection: {3}", deviceInfo->getName(), deviceInfo->getPid(), deviceInfo->getDeviceSn(),
                     deviceInfo->getConnectionType());
        }
    }
}

std::weak_ptr<DeviceManager>   DeviceManager::instanceWeakPtr_;
std::mutex                     DeviceManager::instanceMutex_;
std::shared_ptr<DeviceManager> DeviceManager::getInstance() {
    std::unique_lock<std::mutex> lock(instanceMutex_);
    auto                         instance = instanceWeakPtr_.lock();
    if(!instance) {
        instance         = std::shared_ptr<DeviceManager>(new DeviceManager());
        instanceWeakPtr_ = instance;
    }
    return instance;
}

DeviceManager::DeviceManager() : destroy_(false), callbackId_(INVALID_CALLBACK_ID), multiDeviceSyncIntervalMs_(0) {
    LOG_DEBUG("DeviceManager init ...");

    deviceActivityManager_ = std::make_shared<DeviceActivityManager>();
    startDeviceActivitySync();

#if defined(BUILD_USB_PAL)
    LOG_DEBUG("Enable USB Device Enumerator ...");
    BEGIN_TRY_EXECUTE({
        auto usbDeviceEnumerator = /*  */
            std::make_shared<UsbDeviceEnumerator>([&](const DeviceEnumInfoList &removed, const DeviceEnumInfoList &added) { onDeviceChanged(removed, added); });
        deviceEnumerators_.emplace_back(usbDeviceEnumerator);
    })
    CATCH_EXCEPTION_AND_LOG(DEBUG, "USB device enumerator creation failed: USB devices not supported");
#endif

    // don't create net pal here, enable it by enableNetDeviceEnumeration
    // #if defined(BUILD_NET_PAL)
    //     LOG_DEBUG("Enable Net Device Enumerator ...");
    //     auto netDeviceEnumerator =
    //         std::make_shared<NetDeviceEnumerator>([&](const DeviceEnumInfoList &removed, const DeviceEnumInfoList &added) { onDeviceChanged(removed, added);
    //         });
    //     deviceEnumerators_.emplace_back(netDeviceEnumerator);
    // #endif

    auto deviceInfoList = getDeviceInfoList();
    printDeviceList("Current found device(s)", deviceInfoList);
    LOG_DEBUG("DeviceManager construct done!");
}

DeviceManager::~DeviceManager() noexcept {
    LOG_DEBUG("DeviceManager destroy ...");
    destroy_ = true;

    disableDeviceClockSync();
    stopDeviceActivitySync();

    std::vector<std::shared_ptr<IDeviceEnumerator>> enumerators;
    std::lock_guard<std::mutex> lifecycleLock(enumeratorLifecycleMutex_);
    {
        std::lock_guard<std::mutex> lock(enumeratorMutex_);
        enumerators.swap(deviceEnumerators_);
    }
    for(auto &enumerator: enumerators) {
        if(enumerator) {
            enumerator->stop();
        }
    }

    LOG_DEBUG("DeviceManager Destructors done");
}

std::vector<std::shared_ptr<IDeviceEnumerator>> DeviceManager::getDeviceEnumeratorsSnapshot() const {
    std::lock_guard<std::mutex> lock(enumeratorMutex_);
    return deviceEnumerators_;
}

std::shared_ptr<IDevice> DeviceManager::createNetDevice(std::string address, uint16_t port, OBDeviceAccessMode accessMode) {
#if defined(BUILD_NET_PAL)
    LOG_DEBUG("DeviceManager createNetDevice.... address={0}, port={1}", address, port);
    DeviceEnumInfoList deviceInfoList;
    for(auto &enumerator: getDeviceEnumeratorsSnapshot()) {
        auto infos = enumerator->getDeviceInfoList();
        deviceInfoList.insert(deviceInfoList.end(), infos.begin(), infos.end());
    }
    for(auto &info: deviceInfoList) {
        if(info->getConnectionType() == "Ethernet") {
            auto netPortInfo = std::dynamic_pointer_cast<const NetSourcePortInfo>(info->getSourcePortInfoList().front());
            LOG_INFO("\t- Name: {0}, PID: 0x{1:04x}, SN/ID: {2}, Connection: {3}, MAC:{4}, ip:{5}", info->getName(), info->getPid(), info->getDeviceSn(),
                     info->getConnectionType(), netPortInfo->mac, netPortInfo->address);
            if(netPortInfo->address == address && netPortInfo->port == port) {
                return createDevice(info, accessMode);
            }
        }
    }

    auto deviceInfo = NetDeviceEnumerator::queryNetDevice(address, port);
    if(!deviceInfo) {
        THROW_INVALID_PARAM_EXCEPTION("Failed to query Net Device, address=" + address + ", port=" + std::to_string(port));
    }
    std::shared_ptr<IDevice> device;
    isCustomConnectedDevice_ = true;
    try {
        device = createDevice(deviceInfo, accessMode);
    }
    catch(...) {
        isCustomConnectedDevice_ = false;
        throw;
    }
    isCustomConnectedDevice_ = false;
    {
        std::unique_lock<std::mutex> lock(customConnectedDevicesMutex_);
        auto                         iter = customConnectedDevices_.find(deviceInfo->getUid());
        if(iter == customConnectedDevices_.end()) {
            customConnectedDevices_.insert({ deviceInfo->getUid(), deviceInfo });
        }
    }

    device->postInitialize();
    return device;
#else
    utils::unusedVar(address);
    utils::unusedVar(port);
    utils::unusedVar(accessMode);
    THROW_UNSUPPORTED_OPERATION_EXCEPTION("The library currently compiled does not support network functions. "
                                          "Please turn on the CMAKE \"BUILD_NET_PAL\" option and recompile.");
#endif
}

std::shared_ptr<IDevice> DeviceManager::createDevice(const std::shared_ptr<const IDeviceEnumInfo> &info, OBDeviceAccessMode accessMode) {
    LOG_DEBUG("DeviceManager createDevice with access mode: {}...", accessMode);
    accessMode = DeviceBase::normalizeMode(accessMode);

    // check if the device has been created
    {
        std::unique_lock<std::mutex> lock(createdDevicesMutex_);
        auto                         iter = createdDevices_.begin();
        for(; iter != createdDevices_.end(); ++iter) {
            if(iter->first == info->getUid()) {
                auto dev = iter->second.lock();
                if(!dev) {
                    createdDevices_.erase(iter);
                    break;
                }
                auto devInfo = dev->getInfo();
                if(!dev->isAccessModeMatch(accessMode)) {
                    auto               currentAccessMode = dev->getAccessMode();
                    std::ostringstream oss;
                    oss << "Device has already been created with access mode: " << currentAccessMode << ", but acquire with new access mode : " << accessMode
                        << "! Name: " << devInfo->name_ << ", SN/ID: " << devInfo->deviceSn_ << ", FW : " << devInfo->fwVersion_;
                    THROW_ACCESS_DENIED_EXCEPTION(oss.str());
                }
#if defined(BUILD_NET_PAL)
                if(info->getConnectionType() == "Ethernet") {
                    const auto requestedPort = findNetControlPort(*info);
                    const auto deviceBase    = std::dynamic_pointer_cast<const DeviceBase>(dev);
                    const auto creationInfo  = deviceBase ? deviceBase->getCreationEnumInfo() : nullptr;
                    const auto connectedPort = creationInfo ? findNetControlPort(*creationInfo) : nullptr;

                    if(!requestedPort || !connectedPort || !hasValidEndpoint(*requestedPort) || !hasValidEndpoint(*connectedPort)) {
                        THROW_IO_EXCEPTION("Cannot verify network endpoint for existing device, uid=" + info->getUid());
                    }

                    if(requestedPort->address != connectedPort->address || requestedPort->port != connectedPort->port) {
                        std::ostringstream oss;
                        oss << "Cannot reuse device across network endpoints, uid=" << info->getUid() << ", connected=" << connectedPort->address << ':'
                            << connectedPort->port << ", requested=" << requestedPort->address << ':' << requestedPort->port;
                        THROW_IO_EXCEPTION(oss.str());
                    }
                }
#endif
                LOG_DEBUG("Device has already been created, return existing device! Name: {0}, PID: 0x{1:04x}, SN/ID: {2}, FW: {3}", devInfo->name_,
                          devInfo->pid_, devInfo->deviceSn_, devInfo->fwVersion_);
                return dev;
            }
        }
    }

    // create device
    auto device = info->createDevice(accessMode);
    if(!device->hasAccessControl()) {
        LOG_DEBUG("Access control is not supported on this device. Access mode '{}' was ignored", accessMode);
    }

    // remove activity for the device
    deviceActivityManager_->removeActivity(info->getUid());
    // register callback for reboot
    device->registerRebootCallback([&](const std::shared_ptr<IDevice> device) {
        if(!destroy_ && device && deviceActivityManager_) {
            deviceActivityManager_->notifyDeviceReboot(device->getInfo()->uid_);
        }
    });
    // add to createdDevices_
    {
        std::unique_lock<std::mutex> lock(createdDevicesMutex_);
        createdDevices_.insert({ info->getUid(), device });
    }

    if(!isCustomConnectedDevice_) {
        // initialization that can only be performed after construction is complete
        device->postInitialize();
    }

    auto devInfo = device->getInfo();
    LOG_INFO("Device created successfully! Name: {0}, PID: 0x{1:04x}, SN/ID: {2} FW: {3}", devInfo->name_, devInfo->pid_, devInfo->deviceSn_,
             devInfo->fwVersion_);
    return device;
}

bool DeviceManager::forceIpConfig(std::string deviceUid, const OBNetIpConfig &config) {
#if defined(BUILD_NET_PAL)
    std::shared_ptr<NetDeviceEnumerator> netEnumerator;
    for(auto &enumerator: getDeviceEnumeratorsSnapshot()) {
        netEnumerator = std::dynamic_pointer_cast<NetDeviceEnumerator>(enumerator);
        if(netEnumerator) {
            return netEnumerator->forceIpConfig(deviceUid, config);
        }
    }
    return false;
#else
    utils::unusedVar(deviceUid);
    utils::unusedVar(config);
    return false;
#endif
}

bool DeviceManager::sendActionCommand(uint32_t deviceKey, uint32_t groupKey, uint32_t groupMask, const std::string &destIp, uint64_t scheduledTime) {
#if defined(BUILD_NET_PAL)
    for(auto &enumerator: getDeviceEnumeratorsSnapshot()) {
        auto netEnumerator = std::dynamic_pointer_cast<NetDeviceEnumerator>(enumerator);
        if(netEnumerator) {
            return netEnumerator->sendActionCommand(deviceKey, groupKey, groupMask, destIp, scheduledTime);
        }
    }
    return false;
#else
    utils::unusedVar(deviceKey);
    utils::unusedVar(groupKey);
    utils::unusedVar(groupMask);
    utils::unusedVar(destIp);
    utils::unusedVar(scheduledTime);
    return false;
#endif
}

void DeviceManager::triggerDeviceOffline(std::string deviceUid, bool requery) {
#if defined(BUILD_NET_PAL)
    std::shared_ptr<NetDeviceEnumerator> netEnumerator;
    for(auto &enumerator: getDeviceEnumeratorsSnapshot()) {
        netEnumerator = std::dynamic_pointer_cast<NetDeviceEnumerator>(enumerator);
        if(netEnumerator) {
            netEnumerator->triggerDeviceOffline(deviceUid, requery);
            return;
        }
    }
#else
    utils::unusedVar(deviceUid);
    utils::unusedVar(requery);
#endif
}

void DeviceManager::setGvcpPortscheme(OBGvcpPortScheme scheme) {
#if defined(BUILD_NET_PAL)
    std::shared_ptr<NetDeviceEnumerator> netEnumerator;
    for(auto &enumerator: getDeviceEnumeratorsSnapshot()) {
        netEnumerator = std::dynamic_pointer_cast<NetDeviceEnumerator>(enumerator);
        if(netEnumerator) {
            netEnumerator->setGvcpPortscheme(scheme);
            return;
        }
    }
    THROW_WRONG_API_CALL_SEQUENCE_EXCEPTION("Network device enumeration is disabled, please enable it first");
#else
    utils::unusedVar(scheme);
#endif
}

OBGvcpPortScheme DeviceManager::getGvcpPortscheme() const {
#if defined(BUILD_NET_PAL)
    std::shared_ptr<NetDeviceEnumerator> netEnumerator;
    for(auto &enumerator: getDeviceEnumeratorsSnapshot()) {
        netEnumerator = std::dynamic_pointer_cast<NetDeviceEnumerator>(enumerator);
        if(netEnumerator) {
            return netEnumerator->getGvcpPortscheme();
        }
    }
    LOG_DEBUG("Network device enumeration is disabled now, return the default scheme");
    return OB_GVCP_PORT_SCHEME_STANDARD;
#else
    return OB_GVCP_PORT_SCHEME_STANDARD;
#endif
}

DeviceEnumInfoList DeviceManager::getDeviceInfoList() {
    if(destroy_) {
        return {};
    }

    DeviceEnumInfoList deviceInfoList;
    for(auto &enumerator_: getDeviceEnumeratorsSnapshot()) {
        auto infos = enumerator_->getDeviceInfoList();
        deviceInfoList.insert(deviceInfoList.end(), infos.begin(), infos.end());
    }

#if defined(BUILD_NET_PAL)
    // A device added manually by IP is kept in customConnectedDevices_. If its
    // endpoint later becomes visible to the normal network enumerator, both
    // entries can be returned. In particular, the custom entry may still
    // contain the placeholder SN "Unknown" even though the enumerated entry
    // has the real device identity. Suppress only this narrow duplicate case;
    // keep all other custom devices unchanged.
    auto hasKnownEnumeratedEthernetDeviceWithMac = [&deviceInfoList](const std::string &mac) {
        if(mac.empty()) {
            return false;
        }

        for(const auto &info: deviceInfoList) {
            if(!info || info->getConnectionType() != "Ethernet" || info->getDeviceSn() == "Unknown" || info->getDeviceSn().empty()) {
                continue;
            }

            auto netPort = findNetControlPort(*info);
            if(netPort && getKnownMac(*netPort) == mac) {
                return true;
            }
        }
        return false;
    };
#endif

    {
        std::unique_lock<std::mutex> lock(customConnectedDevicesMutex_);
        std::unique_lock<std::mutex> lock2(createdDevicesMutex_);
        auto                         customIter = customConnectedDevices_.begin();
        while(customIter != customConnectedDevices_.end()) {
            auto createdIter = createdDevices_.find(customIter->first);
            if(createdIter == createdDevices_.end()) {
                customIter = customConnectedDevices_.erase(customIter);
                continue;
            }

            if(createdIter->second.expired()) {
                createdDevices_.erase(createdIter);
                customIter = customConnectedDevices_.erase(customIter);
                continue;
            }

#if defined(BUILD_NET_PAL)
            const auto &customInfo = customIter->second;
            if(customInfo && customInfo->getConnectionType() == "Ethernet" && customInfo->getDeviceSn() == "Unknown") {
                auto netPort = findNetControlPort(*customInfo);
                if(netPort && hasKnownEnumeratedEthernetDeviceWithMac(getKnownMac(*netPort))) {
                    ++customIter;
                    continue;
                }
            }
#else
            const auto &customInfo = customIter->second;
#endif

            deviceInfoList.push_back(customInfo);
            ++customIter;
        }
    }

    return deviceInfoList;
}

OBCallbackId DeviceManager::registerDeviceChangedCallback(DeviceChangedCallback callback) {
    if(!callback) {
        THROW_INVALID_PARAM_EXCEPTION("Device changed callback is nullptr!");
    }

    std::unique_lock<std::mutex> lock(callbackMutex_);
    auto                         callbackId = ++callbackId_;
    devChangedCallbacks_.emplace(callbackId, std::move(callback));
    LOG_DEBUG("Add device changed callback, callback id = {}", callbackId);
    return callbackId;
}

bool DeviceManager::unregisterDeviceChangedCallback(OBCallbackId id) {
    std::unique_lock<std::mutex> lock(callbackMutex_);
    auto                         erasedSize = devChangedCallbacks_.erase(id);
    if(erasedSize > 0) {
        LOG_DEBUG("Erase device changed callback, id = {}, erasedSize = {}", id, erasedSize);
        return true;
    }
    else {
        LOG_DEBUG("Try to erase device changed callback, id = {}, but not found", id);
        return false;
    }
}

void DeviceManager::onDeviceChanged(const DeviceEnumInfoList &removed, const DeviceEnumInfoList &added) {
    if(destroy_) {
        return;
    }

    LOG_INFO("Device changed! removed: {0}, added: {1}", removed.size(), added.size());
    DeviceEnumInfoList confirmedRemoved;
    if(!removed.empty()) {
        std::unique_lock<std::mutex> lock(createdDevicesMutex_);
        for(const auto &info: removed) {
            const auto uid = info->getUid();
            auto iter = createdDevices_.find(uid);
            if(iter != createdDevices_.end()) {
                auto dev = iter->second.lock();
                if(dev) {
#if defined(BUILD_NET_PAL)
                    if(info->getConnectionType() == "Ethernet") {
                        const auto removedPort = findNetControlPort(*info);
                        const auto deviceBase = std::dynamic_pointer_cast<const DeviceBase>(dev);
                        const auto creationInfo = deviceBase ? deviceBase->getCreationEnumInfo() : nullptr;
                        const auto connectedPort = creationInfo ? findNetControlPort(*creationInfo) : nullptr;

                        if(removedPort && connectedPort && hasValidEndpoint(*removedPort) && hasValidEndpoint(*connectedPort)
                           && (removedPort->address != connectedPort->address || removedPort->port != connectedPort->port)) {
                            lock.unlock();
                            const auto identity = probeConnectedEndpoint(*creationInfo, *connectedPort);
                            lock.lock();

                            if(destroy_) {
                                return;
                            }
                            iter = createdDevices_.find(uid);
                            if(iter == createdDevices_.end() || iter->second.lock() != dev) {
                                // The probed handle was removed or replaced while the lock was released.
                                continue;
                            }
                            if(identity == EndpointIdentity::SameDevice) {
                                LOG_INFO("Ignore stale endpoint removal: uid={}, removedIp={}, connectedIp={}", uid, removedPort->address,
                                         connectedPort->address);
                                continue;
                            }
                            if(identity == EndpointIdentity::Unconfirmed) {
                                LOG_WARN("Keep device handle after inconclusive endpoint probes: uid={}, removedIp={}, connectedIp={}", uid,
                                         removedPort->address, connectedPort->address);
                                continue;
                            }
                            LOG_INFO("Deactivate device handle after endpoint identity changed: uid={}, connectedIp={}, port={}", uid,
                                     connectedPort->address, connectedPort->port);
                        }
                    }
#endif

                    dev->registerRebootCallback(nullptr);
                    dev->deactivate(true);
                }
                createdDevices_.erase(iter);
            }
            deviceActivityManager_->removeActivity(uid);
            confirmedRemoved.push_back(info);
        }
    }
    if(confirmedRemoved.empty() && added.empty()) {
        return;
    }
    if(!confirmedRemoved.empty()) {
        printDeviceList("Removed device(s) list", confirmedRemoved);
    }
    auto deviceInfoList = getDeviceInfoList();
    printDeviceList("Current device(s) list", deviceInfoList);

    std::unique_lock<std::mutex> lock(callbackMutex_);
    for(auto &it: devChangedCallbacks_) {
        it.second(confirmedRemoved, added);
    }
}

void DeviceManager::enableDeviceClockSync(void *caller, uint64_t repeatInterval) {
    LOG_DEBUG("Enable multi-device clock sync, repeatInterval={0}ms", repeatInterval);

    // stop previous thread
    disableDeviceClockSync();

    // create new thread
    multiDeviceSyncStop_       = false;
    multiDeviceSyncIntervalMs_ = repeatInterval;
    multiDeviceSyncThread_     = std::thread([this]() {
        do {
            std::unique_lock<std::mutex> lock(createdDevicesMutex_);
            if(!destroy_) {
                for(auto &item: createdDevices_) {
                    auto dev = item.second.lock();
                    if(!dev) {
                        continue;
                    }
                    auto synchronizer = dev->getComponentT<IDeviceClockSynchronizer>(OB_DEV_COMPONENT_DEVICE_CLOCK_SYNCHRONIZER, false);
                    if(synchronizer) {
                        TRY_EXECUTE({
                            synchronizer->timerSyncWithHost();
                            // ensure fitting after time sync
                            auto globalTspFitter = dev->getComponentT<IGlobalTimestampFitter>(libobsensor::OB_DEV_COMPONENT_GLOBAL_TIMESTAMP_FILTER, false);
                            if(globalTspFitter) {
                                globalTspFitter->reFitting(false);
                            }
                        });
                    }
                }
            }
            multiDeviceSyncCv_.wait_for(lock, std::chrono::milliseconds(multiDeviceSyncIntervalMs_));
        } while(multiDeviceSyncIntervalMs_ > 0 && !destroy_);
    });
    multiDeviceSyncCaller_.store(caller);
}

bool DeviceManager::syncDeviceHardwarePPSTime(uint64_t hardwarePPSTime) {
    if(hardwarePPSTime == 0) {
        LOG_ERROR("Sync Device Hardware PPS Time failed: invalid hardwarePPSTime=0");
        return false;
    }

    std::vector<std::shared_ptr<IDevice>> devices;
    {
        std::unique_lock<std::mutex> lock(createdDevicesMutex_);
        devices.reserve(createdDevices_.size());
        for(auto &item: createdDevices_) {
            auto dev = item.second.lock();
            if(dev) {
                devices.emplace_back(std::move(dev));
            }
        }
    }

    bool anyTried   = false;
    bool allSuccess = true;
    for(auto &dev: devices) {
        auto synchronizer = dev->getComponentT<IDeviceClockSynchronizer>(OB_DEV_COMPONENT_DEVICE_CLOCK_SYNCHRONIZER, false);
        if(!synchronizer) {
            continue;
        }

        auto propertyManager = dev->getPropertyServer();
        if(!propertyManager->isPropertySupported(OB_PROP_CHECK_PPS_SYNC_IN_SIGNAL_BOOL, PROP_OP_READ, PROP_ACCESS_INTERNAL)) {
            LOG_DEBUG("Device does not support hardware PPS sync, skipping.");
            continue;
        }

        anyTried = true;
        try {
            bool syncOk = synchronizer->syncDeviceHardwarePPSTime(hardwarePPSTime);
            if(syncOk) {
                auto globalTspFitter = dev->getComponentT<IGlobalTimestampFitter>(OB_DEV_COMPONENT_GLOBAL_TIMESTAMP_FILTER, false);
                if(globalTspFitter) {
                    globalTspFitter->reFitting(false);
                }
            }
            allSuccess = allSuccess && syncOk;
        }
        catch(const std::exception &e) {
            LOG_ERROR("syncDeviceHardwarePPSTime exception: {}", e.what());
            allSuccess = false;
        }
        catch(...) {
            LOG_ERROR("syncDeviceHardwarePPSTime exception: unknown");
            allSuccess = false;
        }
    }

    if(!anyTried) {
        LOG_WARN("No eligible created device for hardware PPS sync.");
        return false;
    }

    return allSuccess;
}

void DeviceManager::disableDeviceClockSync() {
    multiDeviceSyncStop_       = true;
    multiDeviceSyncIntervalMs_ = 0;
    multiDeviceSyncCv_.notify_all();
    if(multiDeviceSyncThread_.joinable()) {
        multiDeviceSyncThread_.join();
    }
    multiDeviceSyncCaller_ = nullptr;
}

void DeviceManager::enableNetDeviceEnumeration(bool enable) {
#if defined(BUILD_NET_PAL)
    LOG_INFO("Enable net device enumeration: {0}", enable);
    bool printCurrentDeviceList = false;
    std::unique_lock<std::mutex> lifecycleLock(enumeratorLifecycleMutex_);

    if(destroy_) {
        return;
    }

    std::shared_ptr<IDeviceEnumerator> removedEnumerator;
    {
        std::lock_guard<std::mutex> lock(enumeratorMutex_);
        auto iter = std::find_if(deviceEnumerators_.begin(), deviceEnumerators_.end(), [](const std::shared_ptr<IDeviceEnumerator> &enumerator) {
            return std::dynamic_pointer_cast<NetDeviceEnumerator>(enumerator) != nullptr;
        });

        if(enable && iter == deviceEnumerators_.end()) {
            // Do not construct while holding enumeratorMutex_: construction
            // starts watcher threads, whose callbacks may query this manager.
            printCurrentDeviceList = true;
        }
        else if(!enable && iter != deviceEnumerators_.end()) {
            removedEnumerator = *iter;
            deviceEnumerators_.erase(iter);
        }
    }

    if(enable && printCurrentDeviceList) {
        auto netDeviceEnumerator = std::make_shared<NetDeviceEnumerator>(
            [&](DeviceEnumInfoList removed, DeviceEnumInfoList added) { onDeviceChanged(removed, added); }, deviceActivityManager_);

        if(destroy_) {
            // The manager began destruction while the enumerator was being
            // constructed. Do not publish it; let its destructor stop it.
            return;
        }

        {
            std::lock_guard<std::mutex> lock(enumeratorMutex_);
            deviceEnumerators_.emplace_back(std::move(netDeviceEnumerator));
        }
    }

    // Destroy outside enumeratorMutex_ so a watcher callback can safely query
    // the manager while stop() joins the watcher threads. The lifecycle lock
    // remains held, preventing a new start until stop has completed.
    removedEnumerator.reset();

    if(printCurrentDeviceList) {
        auto deviceInfoList = getDeviceInfoList();
        printDeviceList("Current device(s) list", deviceInfoList);
    }
#else
    utils::unusedVar(enable);
#endif
}

bool DeviceManager::isNetDeviceEnumerationEnable() const {
#if defined(BUILD_NET_PAL)
    auto enumerators = getDeviceEnumeratorsSnapshot();
    auto iter = std::find_if(enumerators.begin(), enumerators.end(), [](const std::shared_ptr<IDeviceEnumerator> &enumerator) {  //
        return std::dynamic_pointer_cast<NetDeviceEnumerator>(enumerator) != nullptr;
    });
    return iter != enumerators.end();
#endif
    return false;
}

void DeviceManager::startDeviceActivitySync() {
    deviceActivitySyncStopped_ = false;
    deviceActivitySyncThread_  = std::thread([this]() {
        std::mutex                   mutex;
        std::unique_lock<std::mutex> lock(mutex);
        while(!deviceActivitySyncStopped_) {
            deviceActivityCv_.wait_for(lock, std::chrono::milliseconds(1000), [&]() { return deviceActivitySyncStopped_.load(); });
            if(deviceActivitySyncStopped_) {
                break;
            }

            std::unique_lock<std::mutex> devLock(createdDevicesMutex_);
            for(auto &devItem: createdDevices_) {
                auto dev = devItem.second.lock();
                if(!dev) {
                    continue;
                }
                auto activityRecorder = dev->getComponentT<IDeviceActivityRecorder>(OB_DEV_COMPONENT_DEVICE_ACTIVITY_RECORDER, false);
                if(activityRecorder) {
                    deviceActivityManager_->update(devItem.first, activityRecorder.get());
                }
            }
        }
        deviceActivitySyncStopped_ = true;
    });
}

void DeviceManager::stopDeviceActivitySync() {
    deviceActivitySyncStopped_ = true;
    deviceActivityCv_.notify_all();
    if(deviceActivitySyncThread_.joinable()) {
        deviceActivitySyncThread_.join();
    }
}

}  // namespace libobsensor
