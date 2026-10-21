// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "DeviceSeriesInfo.hpp"
#include "DeviceInfoConfig.hpp"
#include "logger/Logger.hpp"
#include "exception/ObException.hpp"
#include "common/DevicePids.hpp"

#include <iostream>
#include <iomanip>
#include <set>
#include <cmrc/cmrc.hpp>
CMRC_DECLARE(ob);

namespace libobsensor {

/**
 * @brief Supported vendor IDs for USB device filtering.
 *
 * Only USB devices whose VID is included in this list will be considered
 * valid during enumeration.
 */
std::unordered_set<uint16_t> supportedUsbVids;
/**
 * @brief Mapping of manufacturer names to vendor IDs for supported devices.
 *
 * This container serves different purposes depending on the device type:
 * - For network (GVCP-based) devices: used to resolve the vendor ID (VID)
 *   from the reported manufacturer name during discovery, and to filter
 *   out unsupported manufacturers.
 * - For USB devices: used to retrieve the manufacturer name from a given VID;
 *   no filtering is performed.
 */
std::unordered_map<std::string, uint16_t> manufacturerVidMap;

// Device VID/PID lists by series
std::vector<DeviceIdentifier> G330DevPids;      // G330
std::vector<DeviceIdentifier> G330LDevPids;     // G330L
std::vector<DeviceIdentifier> DaBaiADevPids;    // DaBaiA
std::vector<DeviceIdentifier> G335LeDevPids;    // G335Le
std::vector<DeviceIdentifier> G435LeDevPids;    // G435Le
std::vector<DeviceIdentifier> EGODevPids;       // EGO
std::vector<DeviceIdentifier> EGO6BDevPids;     // EGO6B
std::vector<DeviceIdentifier> EGOProDevPids;    // EGOPro
std::vector<DeviceIdentifier> EGODepthDevPids;  // EGODepth
std::vector<DeviceIdentifier> WristDevPids;     // Wrist
std::vector<DeviceIdentifier> UMIDevPids;       // Umi

// DeviceInfo lists by series
std::vector<DeviceInfoEntry> G330DeviceInfoList;    // G330
std::vector<DeviceInfoEntry> G435LeDeviceInfoList;  // G435Le
std::vector<DeviceInfoEntry> EGODeviceInfoList;     // EGO
std::vector<DeviceInfoEntry> WristDeviceInfoList;   // Wrist
std::vector<DeviceInfoEntry> UMIDeviceInfoList;     // Umi

std::weak_ptr<DeviceSeriesInfoManager>   DeviceSeriesInfoManager::instanceWeakPtr_;
std::mutex                               DeviceSeriesInfoManager::instanceMutex_;
std::shared_ptr<DeviceSeriesInfoManager> DeviceSeriesInfoManager::getInstance() {
    std::lock_guard<std::mutex> lock(instanceMutex_);
    auto                        instance = instanceWeakPtr_.lock();
    if(!instance) {
        instance         = std::shared_ptr<DeviceSeriesInfoManager>(new DeviceSeriesInfoManager());
        instanceWeakPtr_ = instance;
    }
    return instance;
}

namespace {
std::unordered_set<uint32_t> deviceEnumWhitelist;

void populateHardcodedUsbDevices() {
    auto add = [](uint16_t vid, uint16_t pid) {
        uint32_t key = (static_cast<uint32_t>(vid) << 16) | static_cast<uint32_t>(pid);
        deviceEnumWhitelist.insert(key);
    };
    for(auto pid: BootDevPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: Astra2DevPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: Gemini2DevPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: FemtoMegaDevPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: FemtoBoltDevPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: G305DevPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: OpenNIDevPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: OpenniRgbPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: OpenniAstraPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: OpenNIDualPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: OpenniMonocularPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: OpenniDW2Pids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: OpenniMaxPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
    for(auto pid: LiDARDevPids) {
        add(ORBBEC_DEVICE_VID, pid);
    }
}
}  // namespace

DeviceSeriesInfoManager::DeviceSeriesInfoManager() {
    // load built-in config
    loadXmlConfig("config/DeviceInfoConfig.xml", false);
    // try load external config
    loadXmlConfig("DeviceInfoConfigOEM.xml", true);

    // Populate hardcoded devices only when the Orbbec VID is configured in XML.
    // This allows OEM customers to exclude official devices by removing 0x2BC5 from their XML.
    if(supportedUsbVids.count(ORBBEC_DEVICE_VID) > 0) {
        populateHardcodedUsbDevices();
    }
}

// merge unique b into a
template <typename Container, typename Equal> void merge_unique_into(Container &a, const Container &b, Equal equal) {
    for(const auto &item_b: b) {
        auto it = std::find_if(a.begin(), a.end(), [&](const typename Container::value_type &item_a) { return equal(item_a, item_b); });
        if(it == a.end()) {
            a.push_back(item_b);
        }
    }
}

// Load device configuration from XML file
// This function reads device definitions and manufacturer information from the specified XML config file.
// It populates the global device information map, series containers,
// supporting both internal and external XML configurations.
void DeviceSeriesInfoManager::loadXmlConfig(const std::string &configFileName, bool isExternalConfig) {
    std::function<void(DeviceInfoConfig &)> throwError  = [](DeviceInfoConfig &config) { THROW_INVALID_PARAM_EXCEPTION("Error: " + config.getLastError()); };
    std::function<void(DeviceInfoConfig &)> ignoreError = [](DeviceInfoConfig &config) { LOG_DEBUG("Ignore error: {}", config.getLastError()); };
    std::function<void(DeviceInfoConfig &)> errHandle   = isExternalConfig ? ignoreError : throwError;

    // Load config
    DeviceInfoConfig config;
    if(!config.loadConfigFile(configFileName, isExternalConfig)) {
        errHandle(config);
        return;
    }

    auto                          vidList = config.getVidList();
    std::vector<DeviceIdentifier> g330VidpidList;
    std::vector<DeviceIdentifier> g330LVidpidList;
    std::vector<DeviceIdentifier> daBaiAVidpidList;
    std::vector<DeviceIdentifier> g335LeVidpidList;
    std::vector<DeviceIdentifier> g435LeVidpidList;
    std::vector<DeviceIdentifier> egoVidpidList;
    std::vector<DeviceIdentifier> ego6BVidpidList;
    std::vector<DeviceIdentifier> egoProVidpidList;
    std::vector<DeviceIdentifier> egoDepthVidpidList;
    std::vector<DeviceIdentifier> wristVidpidList;
    std::vector<DeviceIdentifier> umiVidpidList;
    std::vector<DeviceInfoEntry>  g330DevInfoList;
    std::vector<DeviceInfoEntry>  g435LeDevInfoList;
    std::vector<DeviceInfoEntry>  egoDevInfoList;
    std::vector<DeviceInfoEntry>  ego6BDevInfoList;
    std::vector<DeviceInfoEntry>  egoProDevInfoList;
    std::vector<DeviceInfoEntry>  egoDepthDevInfoList;
    std::vector<DeviceInfoEntry>  wristDevInfoList;
    std::vector<DeviceInfoEntry>  umiDevInfoList;
    std::vector<DeviceInfoEntry>  tmpDevInfoList;

    // Get device information for all categories
    if(!config.readDeviceList(CATEGORY_G330_DEVICE, g330VidpidList, g330DevInfoList)) {
        errHandle(config);
        return;
    }
    tmpDevInfoList.clear();
    if(!config.readDeviceList(CATEGORY_G330L_DEVICE, g330LVidpidList, tmpDevInfoList)) {
        errHandle(config);
        return;
    }
    tmpDevInfoList.clear();
    if(!config.readDeviceList(CATEGORY_DABAIA_DEVICE, daBaiAVidpidList, tmpDevInfoList)) {
        errHandle(config);
        return;
    }
    tmpDevInfoList.clear();
    if(!config.readDeviceList(CATEGORY_G335LE_DEVICE, g335LeVidpidList, tmpDevInfoList)) {
        errHandle(config);
        return;
    }
    if(!config.readDeviceList(CATEGORY_G435LE_DEVICE, g435LeVidpidList, g435LeDevInfoList)) {
        errHandle(config);
        return;
    }
    if(!config.readDeviceList(CATEGORY_EGO_DEVICE, egoVidpidList, egoDevInfoList)) {
        errHandle(config);
        return;
    }
    if(!config.readDeviceList(CATEGORY_EGO6B_DEVICE, ego6BVidpidList, ego6BDevInfoList)) {
        // EGO6B was introduced after the external OEM configuration mechanism. Keep existing
        // OEM XML files valid when they do not yet contain this optional new category; the built-in
        // configuration must always contain it.
        if(!isExternalConfig) {
            errHandle(config);
            return;
        }
    }
    if(!config.readDeviceList(CATEGORY_EGOPRO_DEVICE, egoProVidpidList, egoProDevInfoList)) {
        errHandle(config);
        return;
    }
    if(!config.readDeviceList(CATEGORY_EGODEPTH_DEVICE, egoDepthVidpidList, egoDepthDevInfoList)) {
        errHandle(config);
        return;
    }
    if(!config.readDeviceList(CATEGORY_WRIST_DEVICE, wristVidpidList, wristDevInfoList)) {
        errHandle(config);
        return;
    }
    if(!config.readDeviceList(CATEGORY_UMI_DEVICE, umiVidpidList, umiDevInfoList)) {
        errHandle(config);
        return;
    }
    // Read GVCP config
    std::unordered_map<std::string, uint16_t> gvcpConfigList;
    if(!config.readGVCPConfig(gvcpConfigList)) {
        errHandle(config);
        return;
    }

    // Merge config
    // DeviceIdentifier
    auto compareDevId = [](const DeviceIdentifier &a, const DeviceIdentifier &b) { return a.vid_ == b.vid_ && a.pid_ == b.pid_; };
    merge_unique_into(G330DevPids, g330VidpidList, compareDevId);
    merge_unique_into(G330LDevPids, g330LVidpidList, compareDevId);
    merge_unique_into(DaBaiADevPids, daBaiAVidpidList, compareDevId);
    merge_unique_into(G335LeDevPids, g335LeVidpidList, compareDevId);
    merge_unique_into(G435LeDevPids, g435LeVidpidList, compareDevId);
    merge_unique_into(EGODevPids, egoVidpidList, compareDevId);
    merge_unique_into(EGO6BDevPids, ego6BVidpidList, compareDevId);
    merge_unique_into(EGOProDevPids, egoProVidpidList, compareDevId);
    merge_unique_into(EGODepthDevPids, egoDepthVidpidList, compareDevId);
    merge_unique_into(WristDevPids, wristVidpidList, compareDevId);
    merge_unique_into(UMIDevPids, umiVidpidList, compareDevId);
    // DeviceInfoEntry
    auto compareDevInfo = [](const DeviceInfoEntry &a, const DeviceInfoEntry &b) { return a.vid_ == b.vid_ && a.pid_ == b.pid_; };
    merge_unique_into(G330DeviceInfoList, g330DevInfoList, compareDevInfo);
    merge_unique_into(G435LeDeviceInfoList, g435LeDevInfoList, compareDevInfo);
    merge_unique_into(EGODeviceInfoList, egoDevInfoList, compareDevInfo);
    merge_unique_into(EGODeviceInfoList, ego6BDevInfoList, compareDevInfo);
    // EGOPro names share the EGO series info list so name lookup stays unified; the PID
    // identifier lists stay split (EGODevPids vs EGOProDevPids) to drive device-class selection.
    merge_unique_into(EGODeviceInfoList, egoProDevInfoList, compareDevInfo);
    // EGODepth names likewise share the EGO series info list; only EGODepthDevPids drives class selection.
    merge_unique_into(EGODeviceInfoList, egoDepthDevInfoList, compareDevInfo);
    merge_unique_into(WristDeviceInfoList, wristDevInfoList, compareDevInfo);
    merge_unique_into(UMIDeviceInfoList, umiDevInfoList, compareDevInfo);
    // vid list
    for(auto vid: vidList) {
        // If the value already exists, insertion is ignored
        supportedUsbVids.insert(vid);
    }
    // GVCP config: Insert key-value pair into the map.
    for(const auto &kv: gvcpConfigList) {
        // If the value already exists, insertion is ignored
        manufacturerVidMap.insert(kv);
    }

    // Collect (VID,PID) pairs from this config into the global USB whitelist
    auto collectVidPid = [](const std::vector<DeviceIdentifier> &list) {
        for(const auto &dev: list) {
            uint32_t key = (static_cast<uint32_t>(dev.vid_) << 16) | static_cast<uint32_t>(dev.pid_);
            deviceEnumWhitelist.insert(key);
        }
    };
    collectVidPid(g330VidpidList);
    collectVidPid(g330LVidpidList);
    collectVidPid(daBaiAVidpidList);
    collectVidPid(g335LeVidpidList);
    collectVidPid(g435LeVidpidList);
    collectVidPid(egoVidpidList);
    collectVidPid(ego6BVidpidList);
    collectVidPid(egoProVidpidList);
    collectVidPid(egoDepthVidpidList);
    collectVidPid(wristVidpidList);
    collectVidPid(umiVidpidList);
}

bool isDeviceInContainer(const std::vector<DeviceIdentifier> &deviceContainer, const uint32_t &vid, const uint32_t &pid) {
    return std::find_if(deviceContainer.begin(), deviceContainer.end(),
                        [vid, pid](const DeviceIdentifier &device) { return device.vid_ == vid && device.pid_ == pid; })
           != deviceContainer.end();
}

bool isDeviceInOrbbecSeries(const std::vector<uint16_t> &deviceContainer, const uint32_t &vid, const uint32_t &pid) {
    if(vid != ORBBEC_DEVICE_VID) {
        return false;
    }
    return std::find(deviceContainer.begin(), deviceContainer.end(), pid) != deviceContainer.end();
}

bool isEgoProDevice(uint32_t vid, uint32_t pid) {
    return isDeviceInContainer(EGOProDevPids, vid, pid);
}

bool isEgo6BDevice(uint32_t vid, uint32_t pid) {
    return isDeviceInContainer(EGO6BDevPids, vid, pid);
}

bool isEgoDepthDevice(uint32_t vid, uint32_t pid) {
    return isDeviceInContainer(EGODepthDevPids, vid, pid);
}

bool isSupportedDevice(uint32_t vid, uint32_t pid) {
    // When the Orbbec VID is not configured via XML (e.g. OEM customers who replaced DeviceInfoConfig.xml), the bootloader device is not in the whitelist but
    // must remain reachable for firmware recovery.
    if(vid == ORBBEC_DEVICE_VID && pid == 0x0501 && supportedUsbVids.count(ORBBEC_DEVICE_VID) == 0) {
        return true;
    }
#if defined(_WIN32) || defined(__linux__)
    // EGO recovery/boot device exposed by the SigmaStar ROM and U-Boot USB
    // mass-storage gadget. Keep this whitelist narrow: other 0x1B20 devices
    // are not OpenOrbbecSDK devices.
    if(vid == 0x1B20 && (pid == 0x0300 || pid == 0x0301)) {
        return true;
    }
#endif
    // EgoPro firmware-upgrade device in RockUSB download (Loader) mode, exposed
    // by the Rockchip "USB download gadget". macOS uses the same libusb
    // enumerator as Linux, so it must not be filtered before EgoProBoadDeviceInfo
    // can match this vendor-specific interface. Keep the whitelist narrow to the
    // single known VID/PID pair.
    if(vid == EGOPRO_BOADER_VID && (pid == EGOPRO_BOADER_PID || pid == UMI_FINGER_BOADER_PID)) {
        return true;
    }

    uint32_t key = (static_cast<uint32_t>(vid) << 16) | static_cast<uint32_t>(pid);
    return deviceEnumWhitelist.count(key) > 0;
}

bool isSupportedOemBootloaderNetworkDevice(const std::string &manufacturer, uint32_t pid, uint32_t &vid) {
    // Whitelist for OEM bootloader identification: only the latest supported bootloader device (PID 0x0501) is accepted.
    if(manufacturer == "Orbbec" && pid == 0x0501) {
        vid = ORBBEC_DEVICE_VID;
        return true;
    }
    vid = 0;
    return false;
}

}  // namespace libobsensor
