// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "UsbDeviceEnumerator.hpp"
#include "common/DevicePids.hpp"
#include "utils/Utils.hpp"
#include <unordered_set>

#include "gemini305/G305DeviceInfo.hpp"
#include "gemini330/G330DeviceInfo.hpp"
#include "gemini2/G2DeviceInfo.hpp"
#include "astra2/Astra2DeviceInfo.hpp"
#include "femtobolt/FemtoBoltDeviceInfo.hpp"
#include "femtomega/FemtoMegaDeviceInfo.hpp"
#include "ego/EGODeviceInfo.hpp"
#include "ego/WristDeviceInfo.hpp"
#include "ego/boot/EGOBootDeviceInfo.hpp"
#include "ego/boot/EgoProBoadDeviceInfo.hpp"
#include "openni/OpenNIDeviceInfo.hpp"
#include "bootloader/BootDeviceInfo.hpp"

namespace libobsensor {
namespace {
const auto USB_ACCESS_RETRY_INTERVAL = std::chrono::milliseconds(250);
const auto USB_ACCESS_RETRY_TIMEOUT  = std::chrono::seconds(5);
}  // namespace

UsbDeviceEnumerator::UsbDeviceEnumerator(DeviceChangedCallback callback) : platform_(Platform::getInstance()) {
    devChangedCallback_ = [callback, this](const DeviceEnumInfoList &removedList, const DeviceEnumInfoList &addedList) {
        (void)this;
#ifdef __ANDROID__
        // On the Android platform, it is necessary to call back to Java in the same thread, and complete the release of relevant resources in the callback
        // function.
        callback(removedList, addedList);
#elif defined(__linux__)
        // Solve the problem of deadlock caused by multiple callbacks in a short period of time in Linux, and the related interfaces that access libusb are
        // called in the user callback function.
        auto cbThread = std::thread(callback, removedList, addedList);
        cbThread.detach();
#else
        // On the WIN platform, since the callback is called by MF-related threads, if the callback is directly made to the user program without switching
        // threads, the user program needs to update the MFC interface, which will cause the program to crash;
        if(devChangedCallbackThread_.joinable()) {
            devChangedCallbackThread_.join();
        }
        devChangedCallbackThread_ = std::thread(callback, removedList, addedList);
#endif
    };

    bool pendingDeviceAccess = false;
    deviceInfoList_           = queryArrivalDevice(true, &pendingDeviceAccess);
    // Initial discovery runs before the watcher starts; retry even if no new arrival follows.
    newUsbPortArrival_ = pendingDeviceAccess;

    deviceArrivalHandleThread_ = std::thread(&UsbDeviceEnumerator::deviceArrivalHandleThreadFunc, this);
    deviceRemovalHandleThread_ = std::thread(&UsbDeviceEnumerator::deviceRemovalHandleThreadFunc, this);

    deviceWatcher_ = platform_->createUsbDeviceWatcher();
    deviceWatcher_->start([this](OBDeviceChangedType changedType, std::string url) { return onPlatformDeviceChanged(changedType, url); });

    std::unique_lock<std::recursive_mutex> lock(deviceInfoListMutex_);
    if(!deviceInfoList_.empty()) {
        LOG_DEBUG("Found {} device(s):", deviceInfoList_.size());
        for(auto &deviceInfo: deviceInfoList_) {
            LOG_DEBUG("  - Name: {}, PID: 0x{:04X}, SN/ID: {}, connection: {}", deviceInfo->getName(), deviceInfo->getPid(), deviceInfo->getDeviceSn(),
                      deviceInfo->getConnectionType());
        }
    }
    else {
        LOG_DEBUG("No matched usb device found!");
    }
}

UsbDeviceEnumerator::~UsbDeviceEnumerator() noexcept {
    stop();
    deviceWatcher_.reset();
    platform_.reset();
}

void UsbDeviceEnumerator::stop() {
    // Set the shutdown flag while holding each waiter's mutex before notifying, so a
    // worker thread cannot miss the wakeup by entering its wait right after the notify.
    {
        std::lock_guard<std::mutex> lock(newUsbPortArrivalMutex_);
        destroy_ = true;
    }
    newUsbPortArrivalCV_.notify_all();
    if(deviceArrivalHandleThread_.joinable()) {
        deviceArrivalHandleThread_.join();
    }

    {
        // Locking under deviceRemovalMutex_ synchronizes the removal waiter's wakeup;
        // required even though destroy_ is already true. Do not remove.
        std::lock_guard<std::mutex> lock(deviceRemovalMutex_);
        destroy_ = true;
    }
    deviceRemovalCV_.notify_all();
    if(deviceRemovalHandleThread_.joinable()) {
        deviceRemovalHandleThread_.join();
    }

    if(devChangedCallbackThread_.joinable()) {
        devChangedCallbackThread_.join();
    }

    if(deviceWatcher_) {
        deviceWatcher_->stop();
    }
}

bool UsbDeviceEnumerator::onPlatformDeviceChanged(OBDeviceChangedType changeType, std::string devUid) {
    if(changeType == OB_DEVICE_REMOVED) {
        std::lock_guard<std::mutex> lock(deviceRemovalMutex_);
        deviceRemovalUidSet_.emplace(devUid);
        deviceRemovalCV_.notify_all();
    }
    else {  // OB_DEVICE_ARRIVAL
        {
            std::lock_guard<std::mutex> lock(newUsbPortArrivalMutex_);
            newUsbPortArrival_ = true;
        }
        newUsbPortArrivalCV_.notify_all();
    }

    return true;  // default
}

DeviceEnumInfoList UsbDeviceEnumerator::queryRemovedDevice(std::unordered_set<std::string> deviceRemovalUidSet) {
    auto portInfoList = currentUsbPortInfoList_;
    auto canBeRemoved = [&deviceRemovalUidSet](const std::shared_ptr<const SourcePortInfo> &item) {
        auto port = std::dynamic_pointer_cast<const USBSourcePortInfo>(item);
        if(port == nullptr) {
            return false;
        }
        else if(deviceRemovalUidSet.count(port->url)) {
            LOG_DEBUG("usb device will be removed: {}", port->url);
            return true;
        }
        else if(deviceRemovalUidSet.count(port->infUrl)) {
            LOG_DEBUG("usb device will be removed: {}", port->infUrl);
            return true;
        }
        return false;
    };
    portInfoList.erase(std::remove_if(portInfoList.begin(), portInfoList.end(), canBeRemoved), portInfoList.end());

    LOG_DEBUG("Current usb device port list:");
    for(const auto &item: portInfoList) {
        auto portInfo = std::dynamic_pointer_cast<const USBSourcePortInfo>(item);
        LOG_DEBUG(" - {0} | {1}", portInfo->infUrl, portInfo->infName);
    }

    std::unique_lock<std::recursive_mutex> lock(deviceInfoListMutex_);
    if(portInfoList != currentUsbPortInfoList_) {
        currentUsbPortInfoList_           = portInfoList;
        DeviceEnumInfoList curList        = usbDeviceInfoMatch(portInfoList);
        auto               removedDevList = utils::subtract_sets(deviceInfoList_, curList);
        deviceInfoList_                   = curList;
        return removedDevList;
    }
    return {};
}

DeviceEnumInfoList UsbDeviceEnumerator::queryArrivalDevice(bool includeGmsl, bool *pendingDeviceAccess, bool *scanSucceeded) {
    std::unique_lock<std::recursive_mutex> lock(deviceInfoListMutex_);
    auto                                   portInfoList = platform_->queryUsbSourcePortInfos(includeGmsl, pendingDeviceAccess, scanSucceeded);
    if(scanSucceeded && !*scanSucceeded) {
        return {};
    }
    auto currentDeviceInfoListTemp = deviceInfoList_;
    if(portInfoList != currentUsbPortInfoList_) {
        LOG_DEBUG("Current usb device port list:");
        for(const auto &item: portInfoList) {
            auto portInfo = std::dynamic_pointer_cast<const USBSourcePortInfo>(item);
            LOG_DEBUG(" - {0} | {1}", portInfo->infUrl, portInfo->infName);
        }
        DeviceEnumInfoList curList = usbDeviceInfoMatch(portInfoList);

        auto addDevList = utils::subtract_sets(curList, currentDeviceInfoListTemp);
        for(const auto &item: addDevList) {
            currentUsbPortInfoList_.insert(currentUsbPortInfoList_.end(), item->getSourcePortInfoList().begin(), item->getSourcePortInfoList().end());
        }

        return addDevList;
    }
    return {};
}

DeviceEnumInfoList UsbDeviceEnumerator::usbDeviceInfoMatch(const SourcePortInfoList portInfoList) {
    DeviceEnumInfoList deviceInfoList;

    auto g305Devs = G305DeviceInfo::pickDevices(portInfoList);
    std::copy(g305Devs.begin(), g305Devs.end(), std::back_inserter(deviceInfoList));

    auto g330Devs = G330DeviceInfo::pickDevices(portInfoList);
    std::copy(g330Devs.begin(), g330Devs.end(), std::back_inserter(deviceInfoList));

    auto g2Devs = G2DeviceInfo::pickDevices(portInfoList);
    std::copy(g2Devs.begin(), g2Devs.end(), std::back_inserter(deviceInfoList));

    auto a2Devs = Astra2DeviceInfo::pickDevices(portInfoList);
    std::copy(a2Devs.begin(), a2Devs.end(), std::back_inserter(deviceInfoList));

    auto femtoBoltDevs = FemtoBoltDeviceInfo::pickDevices(portInfoList);
    std::copy(femtoBoltDevs.begin(), femtoBoltDevs.end(), std::back_inserter(deviceInfoList));

    auto femtoMegaDevs = FemtoMegaDeviceInfo::pickDevices(portInfoList);
    std::copy(femtoMegaDevs.begin(), femtoMegaDevs.end(), std::back_inserter(deviceInfoList));

    auto egoDevs = EGODeviceInfo::pickDevices(portInfoList);
    std::copy(egoDevs.begin(), egoDevs.end(), std::back_inserter(deviceInfoList));

    auto wristDevs = WristDeviceInfo::pickDevices(portInfoList);
    std::copy(wristDevs.begin(), wristDevs.end(), std::back_inserter(deviceInfoList));

    auto egoBootDevs = EGOBootDeviceInfo::pickDevices(portInfoList);
    std::copy(egoBootDevs.begin(), egoBootDevs.end(), std::back_inserter(deviceInfoList));

    auto egoProBoadDevs = EgoProBoadDeviceInfo::pickDevices(portInfoList);
    std::copy(egoProBoadDevs.begin(), egoProBoadDevs.end(), std::back_inserter(deviceInfoList));

    auto openniDevs = OpenNIDeviceInfo::pickDevices(portInfoList);
    std::copy(openniDevs.begin(), openniDevs.end(), std::back_inserter(deviceInfoList));

    auto bootDevs = BootDeviceInfo::pickDevices(portInfoList);
    std::copy(bootDevs.begin(), bootDevs.end(), std::back_inserter(deviceInfoList));

    return deviceInfoList;
}

void UsbDeviceEnumerator::deviceArrivalHandleThreadFunc() {
    bool retryPendingDeviceAccess = false;
    std::chrono::steady_clock::time_point retryDeadline;
    while(!destroy_) {
        {
            // Wait on the shared mutex that protects newUsbPortArrival_ and destroy_, so
            // arrival notifications and shutdown signals cannot be lost.
            std::unique_lock<std::mutex> lk(newUsbPortArrivalMutex_);
            if(retryPendingDeviceAccess) {
                // Wait without holding the device-list mutex, and wake immediately on shutdown.
                newUsbPortArrivalCV_.wait_for(lk, USB_ACCESS_RETRY_INTERVAL, [&]() { return newUsbPortArrival_ || destroy_; });
            }
            else {
                newUsbPortArrivalCV_.wait(lk, [&]() { return newUsbPortArrival_ || destroy_; });
            }
            if(destroy_) {
                break;
            }
            if(newUsbPortArrival_) {
                uint16_t delayTime = 1000;
#ifdef OS_MACOS
                delayTime = 3000;
#endif
                do {
                    newUsbPortArrival_ = false;
                    newUsbPortArrivalCV_.wait_for(lk, std::chrono::milliseconds(delayTime));
                } while(!destroy_ && newUsbPortArrival_);
                retryDeadline = std::chrono::steady_clock::now() + USB_ACCESS_RETRY_TIMEOUT;
            }
        }

        if(destroy_) {
            break;
        }

        DeviceEnumInfoList addedDevList;
        DeviceEnumInfoList removedDevList;
        bool               pendingDeviceAccess = false;
        bool               scanSucceeded       = false;
        {
            std::unique_lock<std::recursive_mutex> lock(deviceInfoListMutex_);
            addedDevList   = queryArrivalDevice(false, &pendingDeviceAccess, &scanSucceeded);
            removedDevList = findMatchingGmslDeviceByUsb(addedDevList);
            for(auto &item: addedDevList) {
                deviceInfoList_.emplace_back(item);
            }
        }

        if(!scanSucceeded) {
            // A failed scan cannot confirm that permissions recovered. Preserve an
            // active retry without starting a new window or extending its deadline.
            pendingDeviceAccess = retryPendingDeviceAccess;
        }
        if(pendingDeviceAccess && !retryPendingDeviceAccess) {
            LOG_INFO("usb_enumeration_access_retry_started sn= timeout_ms=5000 interval_ms=250");
        }
        else if(!pendingDeviceAccess && retryPendingDeviceAccess) {
            LOG_INFO("usb_enumeration_access_retry_finished sn= result=no_pending_access");
        }
        retryPendingDeviceAccess = pendingDeviceAccess && std::chrono::steady_clock::now() < retryDeadline;
        if(pendingDeviceAccess && !retryPendingDeviceAccess) {
            LOG_WARN("usb_enumeration_access_retry_timeout sn= timeout_ms=5000 action=check_udev_rules_and_reconnect");
        }

        if(!addedDevList.empty()) {
            LOG_DEBUG("device list changed: added={0}, current={1}", addedDevList.size(), deviceInfoList_.size());
            if(!deviceInfoList_.empty()) {
                LOG_DEBUG("Current device list: ");
                for(auto &deviceInfo: deviceInfoList_) {
                    LOG_DEBUG("  - Name: {}, PID: 0x{:04X}, SN/ID: {}", deviceInfo->getName(), deviceInfo->getPid(), deviceInfo->getDeviceSn());
                }
            }
            std::unique_lock<std::mutex> lock(callbackMutex_);
            if(!destroy_ && devChangedCallback_) {
                devChangedCallback_(removedDevList, addedDevList);
            }
        }
    }
}

void UsbDeviceEnumerator::deviceRemovalHandleThreadFunc() {
    while(!destroy_) {
        std::unordered_set<std::string> removalUidList{};
        {
            // Wait on deviceRemovalMutex_, which also protects deviceRemovalUidSet_ and is
            // held by the notifier, so removal notifications and shutdown signals are not lost.
            std::unique_lock<std::mutex> lk(deviceRemovalMutex_);
            deviceRemovalCV_.wait(lk, [&]() { return !deviceRemovalUidSet_.empty() || destroy_; });
            if(destroy_) {
                break;
            }
            // copy list
            removalUidList.swap(deviceRemovalUidSet_);
        }
        std::vector<std::shared_ptr<const IDeviceEnumInfo>> removedDevList;
        {
            std::unique_lock<std::recursive_mutex> lock(deviceInfoListMutex_);
            removedDevList = queryRemovedDevice(removalUidList);
            for(auto iter = deviceInfoList_.begin(); iter != deviceInfoList_.end();) {
                if(removalUidList.count((*iter)->getUid())) {
                    iter = deviceInfoList_.erase(iter);
                }
                else {
                    iter++;
                }
            }
        }
        if(removedDevList.size()) {
            LOG_DEBUG("device list changed: removed={0}, current={1}", removedDevList.size(), deviceInfoList_.size());
            if(!removedDevList.empty()) {
                LOG_DEBUG("Removed device list:");
                for(auto &deviceInfo: removedDevList) {
                    LOG_DEBUG("  - Name: {}, PID: 0x{:04X}, SN/ID: {}", deviceInfo->getName(), deviceInfo->getPid(), deviceInfo->getDeviceSn());
                }
            }
            if(!deviceInfoList_.empty()) {
                LOG_DEBUG("Remained device list:");
                for(auto &deviceInfo: deviceInfoList_) {
                    LOG_DEBUG("  - Name: {}, PID: 0x{:04X}, SN/ID: {}", deviceInfo->getName(), deviceInfo->getPid(), deviceInfo->getDeviceSn());
                }
            }
            std::unique_lock<std::mutex> lock(callbackMutex_);
            if(!destroy_ && devChangedCallback_) {
                devChangedCallback_(removedDevList, {});
            }
        }
    }
}

DeviceEnumInfoList UsbDeviceEnumerator::getDeviceInfoList() {
    std::unique_lock<std::recursive_mutex> lock(deviceInfoListMutex_);
    return deviceInfoList_;
}

void UsbDeviceEnumerator::setDeviceChangedCallback(DeviceChangedCallback callback) {
    std::unique_lock<std::mutex> lock(callbackMutex_);
    devChangedCallback_ = [callback, this](const DeviceEnumInfoList &removedList, const DeviceEnumInfoList &addedList) {
        (void)this;
#ifdef __ANDROID__
        // On the Android platform, it is necessary to call back to Java in the same thread, and complete the release of relevant resources in the callback
        // function.
        callback(removedList, addedList);
#elif defined(__linux__)
        // Solve the problem of deadlock caused by multiple callbacks in a short period of time in Linux, and the related interfaces that access libusb are
        // called in the user callback function.
        auto cbThread = std::thread(callback, removedList, addedList);
        cbThread.detach();
#else
        // On the WIN platform, since the callback is called by MF-related threads, if the callback is directly made to the user program without switching
        // threads, the user program needs to update the MFC interface, which will cause the program to crash;

        if(devChangedCallbackThread_.joinable()) {
            devChangedCallbackThread_.join();
        }
        // auto cb = [this, removedList, addedList](){
        //     LOG_ERROR("device changed callback begin";
        //     callback(removedList, addedList);
        //     LOG_ERROR("device changed callback end";
        // };
        // devChangedCallbackThread_ = std::thread(cb);
        devChangedCallbackThread_ = std::thread(callback, removedList, addedList);
#endif
    };
}

DeviceEnumInfoList UsbDeviceEnumerator::findMatchingGmslDeviceByUsb(const DeviceEnumInfoList &addedDevList) {
    DeviceEnumInfoList              matchedDevList;
    std::unordered_set<std::string> addedDeviceSNs;
    for(const auto &item: addedDevList) {
        const auto &sn  = item->getDeviceSn();
        const auto  pid = item->getPid();
        const auto  vid = item->getVid();
        if(!isDeviceInOrbbecSeries(G305DevPids, vid, pid)) {
            continue;
        }
        if(!sn.empty()) {
            addedDeviceSNs.insert(sn);
        }
    }

    if(!addedDeviceSNs.empty()) {
        std::unordered_set<std::shared_ptr<const SourcePortInfo>> matchedPortInfo;

        for(auto iter = deviceInfoList_.begin(); iter != deviceInfoList_.end();) {
            const auto &deviceSn             = (*iter)->getDeviceSn();
            const auto &deviceConnectionType = (*iter)->getConnectionType();
            if(!deviceSn.empty() && addedDeviceSNs.count(deviceSn) && deviceConnectionType == "GMSL2") {
                LOG_DEBUG("Found matching GMSL device with same SN: {} ({}), uid: {}", (*iter)->getName(), deviceSn, (*iter)->getUid());
                matchedDevList.push_back(*iter);

                const auto &sourcePortInfoList = (*iter)->getSourcePortInfoList();
                for(const auto &portInfo: sourcePortInfoList) {
                    matchedPortInfo.insert(portInfo);
                }
                iter = deviceInfoList_.erase(iter);
            }
            else {
                ++iter;
            }
        }
        if(!matchedPortInfo.empty()) {
            currentUsbPortInfoList_.erase(
                std::remove_if(currentUsbPortInfoList_.begin(), currentUsbPortInfoList_.end(),
                               [&matchedPortInfo](const std::shared_ptr<const SourcePortInfo> &port) { return matchedPortInfo.count(port) > 0; }),
                currentUsbPortInfoList_.end());
        }
    }
    return matchedDevList;
}

}  // namespace libobsensor
