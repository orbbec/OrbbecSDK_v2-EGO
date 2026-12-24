// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include <libobsensor/ObSensor.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <exception>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/fs.h>
#include <sys/syscall.h>
#endif
#endif

namespace {


constexpr uint16_t kDeviceControlPort  = 8090;
constexpr char     kSetSyncModeUsage[] = "Usage: set-sync-mode <primary|secondary|secondary-synced|ntp-triggering>";

std::vector<uint8_t> readRawData(const ob::DataAcquisitionDevice &device, OBPropertyID propertyId) {
    std::vector<uint8_t> buffer;
    bool                 failed = false;
    std::string          errorMessage;

    device.getRawData(propertyId, [&](OBDataTranState state, OBDataChunk *chunk) {
        if(static_cast<int>(state) < 0) {
            failed       = true;
            errorMessage = "transfer state " + std::to_string(static_cast<int>(state));
            return;
        }
        if(state == DATA_TRAN_STAT_TRANSFERRING && chunk != nullptr && chunk->data != nullptr) {
            if(chunk->fullDataSize > buffer.size()) {
                buffer.resize(chunk->fullDataSize);
            }
            if(static_cast<uint64_t>(chunk->offset) + chunk->size <= buffer.size()) {
                std::copy(chunk->data, chunk->data + chunk->size, buffer.begin() + chunk->offset);
            }
        }
    });

    if(failed) {
        throw std::runtime_error(errorMessage);
    }
    return buffer;
}

bool exportConvertedCalibYaml(const ob::DataAcquisitionDevice &device, OBPropertyID propertyId, const char *label, const char *outputPath) {
    std::vector<uint8_t> data;
    try {
        if(!device.isPropertySupported(propertyId, OB_PERMISSION_READ)
           || device.isPropertySupported(propertyId, OB_PERMISSION_WRITE)) {
            std::cerr << label << ": expected a read-only property supported by this device or firmware.\n";
            return false;
        }

        data = readRawData(device, propertyId);
    }
    catch(const ob::Error &error) {
        std::cerr << label << ": read failed: " << error.what() << '\n';
        return false;
    }
    catch(const std::exception &error) {
        std::cerr << label << ": read failed: " << error.what() << '\n';
        return false;
    }

    if(data.empty()) {
        std::cerr << label << ": device returned empty data.\n";
        return false;
    }

    std::ofstream output(outputPath, std::ios::binary | std::ios::trunc);
    if(!output) {
        std::cerr << label << ": failed to open output file '" << outputPath << "'.\n";
        return false;
    }
    output.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
    if(!output) {
        std::cerr << label << ": failed to write '" << outputPath << "'.\n";
        return false;
    }

    std::cout << label << ": saved " << data.size() << " bytes to '" << outputPath << "'.\n";
    return true;
}

bool notifySlaveUpgrade(const ob::DataAcquisitionDevice &device) {
    try {
        const auto property = OB_PROP_MASTER_DEVICE_NOTIFY_SLAVE_UPGRADE_BOOL;
        if(!device.isPropertySupported(property, OB_PERMISSION_WRITE)) {
            std::cerr << "Master-to-slave upgrade notification is unsupported by this device or firmware.\n";
            return false;
        }

        device.setBoolProperty(property, true);
        std::cout << "Slave upgrade notification sent.\n";
        return true;
    }
    catch(const ob::Error &error) {
        std::cerr << "Failed to notify slave upgrade: " << error.what() << '\n';
    }
    catch(const std::exception &error) {
        std::cerr << "Failed to notify slave upgrade: " << error.what() << '\n';
    }
    return false;
}

struct SyncModeOption {
    const char           *name;
    OBMultiDeviceSyncMode mode;
};

constexpr SyncModeOption kSyncModes[] = {
    { "primary", OB_MULTI_DEVICE_SYNC_MODE_PRIMARY },
    { "secondary", OB_MULTI_DEVICE_SYNC_MODE_SECONDARY },
    { "secondary-synced", OB_MULTI_DEVICE_SYNC_MODE_SECONDARY_SYNCED },
    { "ntp-triggering", OB_MULTI_DEVICE_SYNC_MODE_NTP_TRIGGERING },
};

constexpr char kSetTimeSyncModeUsage[] = "Usage: set-time-sync-mode <ble-pps|usb-pps|tsf>";

struct TimeSyncModeOption {
    const char    *name;
    OBTimeSyncMode mode;
};

constexpr TimeSyncModeOption kTimeSyncModes[] = {
    { "ble-pps", OB_TIME_SYNC_MODE_BLE_PPS },
    { "usb-pps", OB_TIME_SYNC_MODE_USB_PPS },
    { "tsf", OB_TIME_SYNC_MODE_TSF },
};

void printCommands(bool interactive = false) {
    std::cout << "Commands:\n"
                 "  get-ip                          Read the configured NTP server IP address.\n"
                 "  set-ip <ntp-server-ip>          Set the NTP server address and display the value read back.\n"
                 "                                  Example: set-ip 192.168.1.100\n"
                 "  get-interval                    Read the NTP synchronization interval in seconds.\n"
                 "  set-interval <seconds>          Set the NTP sync interval and verify it by reading it back.\n"
                 "                                  Example: set-interval 60\n"
                 "  get-time-sync-mode              Read the configured time synchronization mode.\n"
                 "  set-time-sync-mode <ble-pps|usb-pps|tsf>  Set the time synchronization mode and verify it by reading it back.\n"
                 "  get-sync-mode                   Read the current multi-device sync mode.\n"
                 "  set-sync-mode <mode>            Set the multi-device sync mode.\n"
                 "                                  primary = primary device\n"
                 "                                  secondary = wait for a trigger before capturing\n"
                 "                                  secondary-synced = capture immediately and sync when a trigger arrives\n"
                 "                                  ntp-triggering = trigger capture at a scheduled UTC time\n"
                 "                                  Example: set-sync-mode ntp-triggering\n"
                 "  get-voice-prompt-language       Read the current device voice prompt language.\n"
                 "  set-voice-prompt-language <0|1|2>  Set the voice prompt language and verify it by reading it back.\n"
                 "                                  0 = Chinese, 1 = English, 2 = Vietnamese (requires firmware support)\n"
                 "  set-quality-inspection <on|off> Set quality inspection and verify it by reading it back.\n"
                 "  get-quality-inspection          Read the current quality inspection state.\n"
                 "  set-wifi-enabled <on|off>       Enable or disable device-side Wi-Fi and verify it by reading it back.\n"
                 "  get-wifi-enabled               Read the device-side Wi-Fi enable state.\n"
                 "  get-audio-volume              Read the EGO speaker volume property (305) and its range.\n"
                 "  set-audio-volume <db>          Set speaker volume in dB and verify it by reading it back.\n"
                 "  set-unified-storage <on|off>   Enable or disable unified storage of SD-card recording files and verify it.\n"
                 "  get-unified-storage             Read the unified SD-card recording storage state.\n"
                 "  set-recording-depth <on|off>   Enable or disable firmware depth recording and verify it.\n"
                 "  get-recording-depth             Read the firmware depth recording state.\n"
                 "  schedule-after-ms <delay-ms>    Schedule exposure after a positive delay using the host clock.\n"
                 "                                  Example: schedule-after-ms 5000 (5 seconds from now)\n"
                 "  schedule-at-us <utc-epoch-us>   Schedule exposure at a future UTC time in Unix epoch microseconds.\n"
                 "                                  Use the same future timestamp on each device for a multi-device test.\n"
                 "  get-utc-tsf-anchor              Read the UTC-to-TSF offset after configuration.\n"
                 "  get-device-model-type           Read the device model type.\n"
                 "  notify-slave-upgrade             Notify slave devices to start firmware upgrade.\n"
                 "  get-converted-camera-calib-yaml Read property 4078 and save converted-camera-calib.yaml.\n"
                 "  get-converted-imu-calib-yaml    Read property 4079 and save converted-imu-calib.yaml.\n";
    if(interactive) {
        std::cout << "  exit                            Close the sample.\n";
    }
    std::cout << "Schedule commands print the requested time. Check the SDK log for firmware warnings.\n";
}

void printUsage() {
    std::cout << "Run without arguments to select USB or network interactively. USB mode opens the first USB device.\n"
                 "Usage: ob_ego_user_special_interfaces (usb <index> | net <device-ipv4>) <command> [value]\n"
                 "USB mode takes a zero-based index into the SDK device list.\n";
    printCommands();
}

std::string readLine(const char *prompt) {
    std::cout << prompt << std::flush;
    std::string value;
    if(!std::getline(std::cin, value)) {
        throw std::runtime_error("Input ended before all required values were entered");
    }
    return value;
}

#ifdef _WIN32
std::string outputArgumentUtf8(const char *argument) {
    const int wideSize = MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, argument, -1, nullptr, 0);
    if(wideSize <= 0) {
        throw std::invalid_argument("Invalid quality report output directory");
    }
    std::wstring wide(static_cast<size_t>(wideSize), L'\0');
    if(MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, argument, -1, &wide[0], wideSize) != wideSize) {
        throw std::invalid_argument("Invalid quality report output directory");
    }

    const int utf8Size = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if(utf8Size <= 0) {
        throw std::invalid_argument("Invalid quality report output directory");
    }
    std::string utf8(static_cast<size_t>(utf8Size), '\0');
    if(WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, &utf8[0], utf8Size, nullptr, nullptr) != utf8Size) {
        throw std::invalid_argument("Invalid quality report output directory");
    }
    utf8.pop_back();
    return utf8;
}
#endif

uint64_t parseUnsigned(const std::string &value) {
    if(value.empty() || value.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("Expected a non-negative integer");
    }
    return std::stoull(value);
}

int32_t parseInt32(const std::string &value) {
    if(value.empty()) {
        throw std::invalid_argument("Expected a signed 32-bit integer");
    }
    size_t parsed = 0;
    const auto signedValue = std::stoll(value, &parsed);
    if(parsed != value.size() || signedValue < (std::numeric_limits<int32_t>::min)()
       || signedValue > (std::numeric_limits<int32_t>::max)()) {
        throw std::invalid_argument("Expected a signed 32-bit integer");
    }
    return static_cast<int32_t>(signedValue);
}

std::shared_ptr<ob::Device> openDevice(const ob::Context &context, const std::string &transport, const char *address) {
    if(transport == "net") {
        if(!address || !*address) {
            throw std::invalid_argument("No device IP address entered");
        }
        auto device = context.createNetDevice(address, kDeviceControlPort);
        std::cout << "Connected to network device " << address << ':' << kDeviceControlPort << '\n';
        return device;
    }
    if(transport != "usb") {
        throw std::invalid_argument("Connection type must be usb or net");
    }

    const auto devices = context.queryDeviceList();
    const auto count   = devices->getCount();
    const auto index   = address ? parseUnsigned(address) : 0;
    if(address && index >= count) {
        throw std::out_of_range("Device index out of range");
    }
    const auto end = address ? static_cast<uint32_t>(index) + 1 : count;
    for(auto deviceIndex = static_cast<uint32_t>(index); deviceIndex < end; ++deviceIndex) {
        const char *type = devices->getConnectionType(deviceIndex);
        if(type && std::string(type).compare(0, 3, "USB") == 0) {
            auto device = devices->getDevice(deviceIndex);
            std::cout << "Using USB device: " << devices->getName(deviceIndex) << " (" << type << ")\n";
            return device;
        }
    }
    if(address) {
        throw std::invalid_argument("Selected device index is not a USB device");
    }
    throw std::runtime_error("No USB device found");
}

std::shared_ptr<ob::Device> openDeviceInteractively(const ob::Context &context) {
    const auto connection = readLine("Connection [u]sb / [n]etwork: ");
    if(connection == "u" || connection == "U") {
        return openDevice(context, "usb", nullptr);
    }
    if(connection == "n" || connection == "N") {
        const auto ip = readLine("Enter device IPv4 address: ");
        return openDevice(context, "net", ip.c_str());
    }
    throw std::invalid_argument("Unknown connection mode. Use u or n");
}

uint64_t exposureTimeAfterMs(uint64_t delayMs) {
    using namespace std::chrono;
    const auto nowUs = duration_cast<microseconds>(system_clock::now().time_since_epoch()).count();
    if(nowUs < 0 || delayMs == 0 || delayMs > ((std::numeric_limits<uint64_t>::max)() - static_cast<uint64_t>(nowUs)) / 1000) {
        throw std::invalid_argument("Delay must produce a future UTC timestamp that fits in uint64_t");
    }
    return static_cast<uint64_t>(nowUs) + delayMs * 1000;
}

const char *syncModeName(OBMultiDeviceSyncMode mode) {
    for(const auto &option: kSyncModes) {
        if(option.mode == mode) {
            return option.name;
        }
    }
    return "unknown";
}

OBMultiDeviceSyncMode parseSyncMode(const std::string &name) {
    for(const auto &option: kSyncModes) {
        if(name == option.name) {
            return option.mode;
        }
    }
    throw std::invalid_argument(kSetSyncModeUsage);
}

void runSyncModeCommand(const ob::DataAcquisitionDevice &device, const char *input) {
    if(!device.isPropertySupported(OB_STRUCT_MULTI_DEVICE_SYNC_CONFIG, OB_PERMISSION_READ)
       || (input && !device.isPropertySupported(OB_STRUCT_MULTI_DEVICE_SYNC_CONFIG, OB_PERMISSION_WRITE))) {
        throw std::runtime_error("Multi-device sync mode is unavailable on this device or firmware");
    }
    if(input) {
        const auto mode = parseSyncMode(input);
        if(!(device.getSupportedMultiDeviceSyncModeBitmap() & mode)) {
            throw std::invalid_argument(std::string("This device does not support sync mode ") + input);
        }

        // Keep the other synchronization settings when changing the mode.
        auto config     = device.getMultiDeviceSyncConfig();
        config.syncMode = mode;
        device.setMultiDeviceSyncConfig(config);
    }

    const auto mode = device.getMultiDeviceSyncMode();
    std::cout << "Current multi-device sync mode: " << syncModeName(mode) << " (" << static_cast<uint32_t>(mode) << ")\n";
}

const char *voicePromptLanguageName(int32_t language) {
    switch(language) {
    case OB_DEVICE_VOICE_PROMPT_LANGUAGE_CHINESE:
        return "Chinese";
    case OB_DEVICE_VOICE_PROMPT_LANGUAGE_ENGLISH:
        return "English";
    case OB_DEVICE_VOICE_PROMPT_LANGUAGE_VIETNAMESE:
        return "Vietnamese";
    default:
        return "unknown";
    }
}

void runVoicePromptLanguageCommand(const ob::DataAcquisitionDevice &device, const char *input) {
    constexpr auto property = OB_PROP_DEVICE_VOICE_PROMPT_LANGUAGE_INT;
    if(!device.isPropertySupported(property, OB_PERMISSION_READ) || (input && !device.isPropertySupported(property, OB_PERMISSION_WRITE))) {
        throw std::runtime_error("Voice prompt language is unavailable on this device or firmware");
    }

    int32_t requested = 0;
    if(input) {
        const auto value = parseUnsigned(input);
        if(value > OB_DEVICE_VOICE_PROMPT_LANGUAGE_VIETNAMESE) {
            throw std::invalid_argument("Usage: set-voice-prompt-language <0|1|2>");
        }
        requested = static_cast<int32_t>(value);
        device.setIntProperty(property, requested);
    }

    const auto current = device.getIntProperty(property);
    if(input && current != requested) {
        throw std::runtime_error("Voice prompt language read-back mismatch: requested " + std::to_string(requested) + ", got "
                                 + std::to_string(current));
    }
    std::cout << (input ? "Verified" : "Current") << " voice prompt language: " << voicePromptLanguageName(current) << " (" << current << ")\n";
}

OBTimeSyncMode parseTimeSyncMode(const std::string &name) {
    for(const auto &option: kTimeSyncModes) {
        if(name == option.name) {
            return option.mode;
        }
    }
    throw std::invalid_argument(kSetTimeSyncModeUsage);
}

void runTimeSyncModeCommand(const ob::DataAcquisitionDevice &device, const char *input) {
    OBTimeSyncMode requested{};
    if(input) {
        requested = parseTimeSyncMode(input);
        device.setTimeSyncMode(requested);
    }

    const auto current = device.getTimeSyncMode();
    if(input && current != requested) {
        throw std::runtime_error(std::string("Time synchronization mode read-back mismatch: requested ") + input + ", got "
                                 + std::to_string(static_cast<int32_t>(current)));
    }
    for(const auto &option: kTimeSyncModes) {
        if(option.mode == current) {
            std::cout << (input ? "Verified" : "Configured") << " time synchronization mode: " << option.name << " ("
                      << static_cast<int32_t>(current) << ")\n";
            return;
        }
    }
    throw std::runtime_error("Unexpected time synchronization mode");
}

void runWifiEnabledCommand(const ob::DataAcquisitionDevice &device, const char *input) {
    constexpr auto property = OB_PROP_DEVICE_WIFI_ENABLE_BOOL;
    if(!device.isPropertySupported(property, OB_PERMISSION_READ)
       || (input && !device.isPropertySupported(property, OB_PERMISSION_WRITE))) {
        throw std::runtime_error("Device-side Wi-Fi enable is unavailable on this device or firmware");
    }

    const bool requested = input && std::string(input) == "on";
    if(input) {
        device.setWifiEnabled(requested);
    }

    const auto current = device.isWifiEnabled();
    if(input && current != requested) {
        throw std::runtime_error(std::string("Device-side Wi-Fi read-back mismatch: requested ") + input
                                 + ", got " + (current ? "on" : "off"));
    }
    std::cout << "Device-side Wi-Fi: " << (current ? "on" : "off") << '\n';
}

void runUnifiedStorageCommand(const ob::DataAcquisitionDevice &device, const char *input) {
    constexpr auto property = OB_PROP_SD_CARD_RECORDING_UNIFIED_STORAGE_ENABLE_BOOL;
    if(!device.isPropertySupported(property, OB_PERMISSION_READ)
       || (input && !device.isPropertySupported(property, OB_PERMISSION_WRITE))) {
        throw std::runtime_error("Unified SD-card recording storage is unavailable on this device or firmware");
    }

    const bool requested = input && std::string(input) == "on";
    if(input) {
        device.setBoolProperty(property, requested);
    }

    const bool current = device.getBoolProperty(property);
    if(input && current != requested) {
        throw std::runtime_error(std::string("Unified SD-card recording storage read-back mismatch: requested ") + input
                                 + ", got " + (current ? "on" : "off"));
    }
    std::cout << "Unified SD-card recording storage: " << (current ? "on" : "off") << '\n';
}

void runRecordingDepthCommand(const ob::DataAcquisitionDevice &device, const char *input) {
    constexpr auto property = OB_PROP_FW_RECORDING_DEPTH_ENABLE_BOOL;
    if(!device.isPropertySupported(property, OB_PERMISSION_READ)
       || (input && !device.isPropertySupported(property, OB_PERMISSION_WRITE))) {
        throw std::runtime_error("Firmware depth recording enable is unavailable on this device or firmware");
    }

    const bool requested = input && std::string(input) == "on";
    if(input) {
        device.setFwRecordingDepthEnabled(requested);
    }

    const bool current = device.isFwRecordingDepthEnabled();
    if(input && current != requested) {
        throw std::runtime_error(std::string("Firmware depth recording read-back mismatch: requested ") + input
                                 + ", got " + (current ? "on" : "off"));
    }
    std::cout << "Firmware depth recording: " << (current ? "on" : "off") << '\n';
}

void runAudioVolumeCommand(const ob::DataAcquisitionDevice &device, const char *input) {
    constexpr auto property = OB_PROP_DEVICE_AUDIO_OUTPUT_VOLUME_INT;
    if(!device.isPropertySupported(property, OB_PERMISSION_READ)
       || (input && !device.isPropertySupported(property, OB_PERMISSION_WRITE))) {
        throw std::runtime_error("Audio output volume property 305 is unavailable on this device or firmware");
    }

    const auto range = device.getIntPropertyRange(property);
    int32_t requested = 0;
    if(input) {
        requested = parseInt32(input);
        if(requested < range.min || requested > range.max
           || (range.step > 0 && (requested - range.min) % range.step != 0)) {
            throw std::out_of_range("Audio volume must be within " + std::to_string(range.min) + " ~ "
                                    + std::to_string(range.max) + " dB, step " + std::to_string(range.step));
        }
        device.setIntProperty(property, requested);
    }

    const auto current = device.getIntProperty(property);
    if(input && current != requested) {
        throw std::runtime_error("Audio output volume read-back mismatch: requested " + std::to_string(requested)
                                 + ", got " + std::to_string(current));
    }
    std::cout << (input ? "Verified" : "Current") << " audio output volume: " << current
              << " dB (range: " << range.min << " ~ " << range.max << ", step " << range.step << ")\n";
}

void validateCommand(const std::string &command, const char *input) {
    const bool readsOnly = command == "get-ip" || command == "get-interval" || command == "get-sync-mode"
                           || command == "get-voice-prompt-language" || command == "get-quality-inspection" || command == "get-wifi-enabled"
                           || command == "get-audio-volume"
                           || command == "get-unified-storage"
                           || command == "get-recording-depth"
                           || command == "get-utc-tsf-anchor"
                           || command == "get-device-model-type"
                           || command == "get-time-sync-mode"
                           || command == "get-converted-camera-calib-yaml"
                           || command == "get-converted-imu-calib-yaml";
    const bool noValueCommand = command == "notify-slave-upgrade";
    const bool needsValue = command == "set-ip" || command == "set-interval" || command == "set-sync-mode" || command == "set-voice-prompt-language"
                            || command == "schedule-after-ms" || command == "schedule-at-us" || command == "set-quality-inspection"
                            || command == "set-wifi-enabled"
                            || command == "set-audio-volume"
                            || command == "set-unified-storage"
                            || command == "set-recording-depth"
                            || command == "set-time-sync-mode";
    if(!readsOnly && !needsValue && !noValueCommand) {
        throw std::invalid_argument("Unknown command: " + command);
    }
    if(needsValue && !input) {
        if(command == "set-sync-mode") {
            throw std::invalid_argument(kSetSyncModeUsage);
        }
        if(command == "set-time-sync-mode") {
            throw std::invalid_argument(kSetTimeSyncModeUsage);
        }
        throw std::invalid_argument(command + " requires one value");
    }
    if((readsOnly || noValueCommand) && input) {
        throw std::invalid_argument(command + " takes no value");
    }
    if(command == "set-quality-inspection" && std::string(input) != "on" && std::string(input) != "off") {
        throw std::invalid_argument("Usage: set-quality-inspection <on|off>");
    }
    if(command == "set-wifi-enabled" && std::string(input) != "on" && std::string(input) != "off") {
        throw std::invalid_argument("Usage: set-wifi-enabled <on|off>");
    }
    if(command == "set-unified-storage" && std::string(input) != "on" && std::string(input) != "off") {
        throw std::invalid_argument("Usage: set-unified-storage <on|off>");
    }
    if(command == "set-recording-depth" && std::string(input) != "on" && std::string(input) != "off") {
        throw std::invalid_argument("Usage: set-recording-depth <on|off>");
    }
}

void runCommand(const ob::DataAcquisitionDevice &device, const std::string &command, const char *input) {
    if(command == "get-ip" || command == "set-ip") {
        if(command == "set-ip") {
            device.setNtpServerIp(input);
        }
        std::cout << "Configured NTP server IP: " << device.getNtpServerIp() << '\n';
    }
    else if(command == "get-interval" || command == "set-interval") {
        if(command == "set-interval") {
            const auto value = parseUnsigned(input);
            if(value > static_cast<uint64_t>((std::numeric_limits<int32_t>::max)())) {
                throw std::out_of_range("NTP interval exceeds INT32_MAX seconds");
            }
            device.setNtpSyncIntervalSec(static_cast<int32_t>(value));
            if(device.getNtpSyncIntervalSec() != static_cast<int32_t>(value)) {
                throw std::runtime_error("NTP interval read-back does not match the requested value");
            }
            std::cout << "Verified NTP synchronization interval: " << value << " s\n";
        }
        else {
            std::cout << "NTP synchronization interval: " << device.getNtpSyncIntervalSec() << " s\n";
        }
    }
    else if(command == "get-time-sync-mode" || command == "set-time-sync-mode") {
        runTimeSyncModeCommand(device, input);
    }
    else if(command == "get-sync-mode" || command == "set-sync-mode") {
        runSyncModeCommand(device, input);
    }
    else if(command == "get-voice-prompt-language" || command == "set-voice-prompt-language") {
        runVoicePromptLanguageCommand(device, input);
    }
    else if(command == "get-quality-inspection" || command == "set-quality-inspection") {
        const bool enabled = input && std::string(input) == "on";
        if(input) {
            device.setBoolProperty(OB_PROP_QUALITY_INSPECTION_ENABLED_BOOL, enabled);
        }
        const auto current = device.getBoolProperty(OB_PROP_QUALITY_INSPECTION_ENABLED_BOOL);
        if(input && current != enabled) {
            throw std::runtime_error(std::string("Quality inspection read-back mismatch: requested ") + input
                                     + ", got " + (current ? "on" : "off"));
        }
        std::cout << "Quality inspection: " << (current ? "on" : "off") << '\n';
    }
    else if(command == "get-wifi-enabled" || command == "set-wifi-enabled") {
        runWifiEnabledCommand(device, input);
    }
    else if(command == "get-audio-volume" || command == "set-audio-volume") {
        runAudioVolumeCommand(device, input);
    }
    else if(command == "get-unified-storage" || command == "set-unified-storage") {
        runUnifiedStorageCommand(device, input);
    }
    else if(command == "get-recording-depth" || command == "set-recording-depth") {
        runRecordingDepthCommand(device, input);
    }
    else if(command == "get-utc-tsf-anchor") {
        const auto property = OB_STRUCT_UTC_TSF_ANCHOR;
        if(!device.isPropertySupported(property, OB_PERMISSION_READ) || device.isPropertySupported(property, OB_PERMISSION_WRITE)) {
            throw std::runtime_error("Expected a read-only Ego timing property for " + command);
        }

        const auto anchor = device.getUtcTsfAnchor();
        std::cout << "UTC/TSF offset: " << anchor.utcTsfOffset << " us\n";
    }
    else if(command == "get-device-model-type") {
        const auto property = OB_STRUCT_DEVICE_MODEL_TYPE;
        if(!device.isPropertySupported(property, OB_PERMISSION_READ) || device.isPropertySupported(property, OB_PERMISSION_WRITE)) {
            throw std::runtime_error("Expected a read-only device model type property");
        }

        std::cout << "Device model type: " << device.getDeviceModelType() << '\n';
    }
    else if(command == "notify-slave-upgrade") {
        if(!notifySlaveUpgrade(device)) {
            throw std::runtime_error("Failed to notify slave upgrade");
        }
    }
    else if(command == "get-converted-camera-calib-yaml") {
        if(!exportConvertedCalibYaml(device, OB_RAW_DATA_CONVERTED_CAMERA_CALIB_YAML,
                                     "Converted camera calibration YAML", "converted-camera-calib.yaml")) {
            throw std::runtime_error("Failed to export converted camera calibration YAML");
        }
    }
    else if(command == "get-converted-imu-calib-yaml") {
        if(!exportConvertedCalibYaml(device, OB_RAW_DATA_CONVERTED_IMU_CALIB_YAML,
                                     "Converted IMU calibration YAML", "converted-imu-calib.yaml")) {
            throw std::runtime_error("Failed to export converted IMU calibration YAML");
        }
    }
    else {
        if(device.isPropertySupported(OB_STRUCT_SCHEDULED_EXPOSURE_TIME, OB_PERMISSION_READ)
           || !device.isPropertySupported(OB_STRUCT_SCHEDULED_EXPOSURE_TIME, OB_PERMISSION_WRITE)) {
            throw std::runtime_error("Expected scheduled exposure to be a write-only property");
        }

        const auto value          = parseUnsigned(input);
        const auto exposureTimeUs = command == "schedule-after-ms" ? exposureTimeAfterMs(value) : value;
        device.setScheduledExposureTime(exposureTimeUs);
        std::cout << "Requested exposure time: " << exposureTimeUs << " UTC epoch us\n";
    }
}

void runInteractive(const ob::DataAcquisitionDevice &device) {
    printCommands(true);
    std::string line;
    while(true) {
        std::cout << "Command: " << std::flush;
        if(!std::getline(std::cin, line)) {
            return;
        }
        std::istringstream tokens(line);
        std::string        command;
        std::string        value;
        std::string        extra;
        if(!(tokens >> command)) {
            continue;
        }
        const char *input = nullptr;
        if(tokens >> value) {
            input = value.c_str();
        }
        if(command == "exit" && !input) {
            return;
        }
        try {
            if(tokens >> extra) {
                throw std::invalid_argument(command + " takes at most one value");
            }
            validateCommand(command, input);
            runCommand(device, command, input);
        }
        catch(const ob::Error &error) {
            std::cerr << "SDK error: " << error.what() << '\n';
        }
        catch(const std::exception &error) {
            std::cerr << error.what() << '\n';
        }
    }
}

}  // namespace

int main(int argc, char **argv) try {
    if(argc == 1) {
#ifdef _WIN32
        SetConsoleCP(CP_UTF8);
        SetConsoleOutputCP(CP_UTF8);
#endif
        ob::Context context;
        const auto  device = ob::DataAcquisitionDevice::fromDevice(openDeviceInteractively(context));
        runInteractive(*device);
        return EXIT_SUCCESS;
    }
    if(argc == 2 && std::string(argv[1]) == "--help") {
        printUsage();
        return EXIT_SUCCESS;
    }
    if(argc < 4 || argc > 5) {
        printUsage();
        return EXIT_FAILURE;
    }

    const std::string command = argv[3];
    const char       *input   = argc == 5 ? argv[4] : nullptr;
#ifdef _WIN32
#endif
    validateCommand(command, input);
    ob::Context context;
    const auto  device = ob::DataAcquisitionDevice::fromDevice(openDevice(context, argv[1], argv[2]));
    runCommand(*device, command, input);
    return EXIT_SUCCESS;
}
catch(const ob::Error &error) {
    std::cerr << "SDK error: " << error.what() << '\n';
    return EXIT_FAILURE;
}
catch(const std::exception &error) {
    std::cerr << error.what() << '\n';
    return EXIT_FAILURE;
}
