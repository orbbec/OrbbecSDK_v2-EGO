// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include <libobsensor/ObSensor.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fcntl.h>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <random>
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

namespace quality_report {

constexpr auto kExportIdleTimeout = std::chrono::minutes(2);

struct DownloadSummary {
    uint32_t downloaded = 0;
    uint32_t skipped = 0;
    uint32_t failed = 0;
};

bool isValidUtf8(const std::string &text) {
    for(size_t offset = 0; offset < text.size();) {
        const auto first = static_cast<uint8_t>(text[offset++]);
        if(first < 0x80) {
            continue;
        }
        const size_t tail = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if(first < 0xc2 || first > 0xf4 || tail > text.size() - offset) {
            return false;
        }
        const auto second = static_cast<uint8_t>(text[offset]);
        if((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) || (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) {
            return false;
        }
        for(size_t i = 0; i < tail; ++i) {
            if((static_cast<uint8_t>(text[offset++]) & 0xc0) != 0x80) {
                return false;
            }
        }
    }
    return true;
}

enum class PublishResult { Saved, Exists, Failed };
enum class DestinationState { Missing, ExistingFile, Unavailable };

#ifdef _WIN32
using NativeName = std::wstring;

NativeName nativeName(const std::string &utf8) {
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.c_str(), -1, nullptr, 0);
    if(count <= 0) {
        throw std::invalid_argument("Invalid UTF-8 quality report path");
    }
    NativeName wide(static_cast<size_t>(count), L'\0');
    if(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.c_str(), -1, &wide[0], count) != count) {
        throw std::invalid_argument("Invalid UTF-8 quality report path");
    }
    wide.pop_back();
    return wide;
}

bool ensureDirectory(const std::wstring &directory) {
    const auto attributes = GetFileAttributesW(directory.c_str());
    if(attributes != INVALID_FILE_ATTRIBUTES) {
        return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    }
    const auto separator = directory.find_last_of(L"\\/");
    if(separator == std::wstring::npos || separator == 0) {
        return false;
    }
    auto parent = directory.substr(0, separator);
    if(parent.back() == L':') {
        parent += L'\\';
    }
    if(parent == directory || !ensureDirectory(parent)) {
        return false;
    }
    if(CreateDirectoryW(directory.c_str(), nullptr)) {
        return true;
    }
    const auto createdAttributes = GetFileAttributesW(directory.c_str());
    return createdAttributes != INVALID_FILE_ATTRIBUTES && (createdAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}
#else
using NativeName = std::string;

NativeName nativeName(const std::string &utf8) {
    return utf8;
}

bool ensureDirectory(const std::string &directory) {
    struct stat info {};
    if(stat(directory.c_str(), &info) == 0) {
        return S_ISDIR(info.st_mode);
    }
    const auto separator = directory.find_last_of('/');
    if(separator != std::string::npos && separator != 0 && !ensureDirectory(directory.substr(0, separator))) {
        return false;
    }
    return mkdir(directory.c_str(), 0777) == 0 || (errno == EEXIST && stat(directory.c_str(), &info) == 0 && S_ISDIR(info.st_mode));
}
#endif

class OutputDirectory {
public:
    ~OutputDirectory() {
#ifndef _WIN32
        if(fd_ >= 0) {
            close(fd_);
        }
#endif
    }

    void open(const std::string &path) {
        if(path.empty() || path.find('\0') != std::string::npos || !isValidUtf8(path)) {
            throw std::invalid_argument("Invalid UTF-8 quality report output directory");
        }
        auto directory = nativeName(path);
#ifdef _WIN32
        const auto capacity = GetFullPathNameW(directory.c_str(), 0, nullptr, nullptr);
        if(capacity == 0) {
            throw std::runtime_error("Cannot resolve quality report output directory");
        }
        std::wstring fullPath(capacity, L'\0');
        const auto   size = GetFullPathNameW(directory.c_str(), capacity, &fullPath[0], nullptr);
        if(size == 0 || size >= capacity) {
            throw std::runtime_error("Cannot resolve quality report output directory");
        }
        fullPath.resize(size);
        directory = std::move(fullPath);
        if(directory.size() > 3 && directory.back() == L'\\' && directory[directory.size() - 2] != L':') {
            directory.pop_back();
        }
        if(directory.compare(0, 4, L"\\\\?\\") != 0 && directory.compare(0, 4, L"\\\\.\\") != 0) {
            if(directory.compare(0, 2, L"\\\\") == 0) {
                directory = L"\\\\?\\UNC\\" + directory.substr(2);
            }
            else {
                directory.insert(0, L"\\\\?\\");
            }
        }
#else
        while(directory.size() > 1 && directory.back() == '/') {
            directory.pop_back();
        }
#endif
        if(!ensureDirectory(directory)) {
            throw std::runtime_error("Cannot create or access quality report output directory");
        }
#ifdef _WIN32
        path_ = directory.back() == L'\\' ? directory : directory + L'\\';
#else
        fd_ = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if(fd_ < 0) {
            throw std::runtime_error("Cannot open quality report output directory");
        }
#endif
    }

    DestinationState destinationState(const NativeName &name) const {
#ifdef _WIN32
        const auto attributes = GetFileAttributesW((path_ + name).c_str());
        if(attributes == INVALID_FILE_ATTRIBUTES) {
            const auto error = GetLastError();
            return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? DestinationState::Missing
                                                                                  : DestinationState::Unavailable;
        }
        return (attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT)
                   ? DestinationState::Unavailable
                   : DestinationState::ExistingFile;
#else
        struct stat info {};
        if(fstatat(fd_, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) {
            return errno == ENOENT ? DestinationState::Missing : DestinationState::Unavailable;
        }
        return S_ISREG(info.st_mode) || S_ISLNK(info.st_mode) ? DestinationState::ExistingFile : DestinationState::Unavailable;
#endif
    }

    std::FILE *createTemporary(const NativeName &name) const {
#ifdef _WIN32
        const auto handle = CreateFileW((path_ + name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if(handle == INVALID_HANDLE_VALUE) {
            return nullptr;
        }
        const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_BINARY | _O_WRONLY);
        if(fd < 0) {
            CloseHandle(handle);
            removeTemporary(name);
            return nullptr;
        }
        auto file = _fdopen(fd, "wb");
        if(!file) {
            _close(fd);
            removeTemporary(name);
        }
#else
        const int fd = openat(fd_, name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if(fd < 0) {
            return nullptr;
        }
        auto file = fdopen(fd, "wb");
        if(!file) {
            close(fd);
            removeTemporary(name);
        }
#endif
        return file;
    }

    PublishResult publish(NativeName &temporary, const NativeName &name) const {
#ifdef _WIN32
        if(MoveFileExW((path_ + temporary).c_str(), (path_ + name).c_str(), 0)) {
            temporary.clear();
            return PublishResult::Saved;
        }
#else
#if defined(__linux__) && defined(SYS_renameat2) && defined(RENAME_NOREPLACE)
        if(syscall(SYS_renameat2, fd_, temporary.c_str(), fd_, name.c_str(), static_cast<unsigned int>(RENAME_NOREPLACE)) == 0) {
            temporary.clear();
            return PublishResult::Saved;
        }
#endif
        if(linkat(fd_, temporary.c_str(), fd_, name.c_str(), 0) == 0) {
            return PublishResult::Saved;
        }
#endif
        return destinationState(name) == DestinationState::ExistingFile ? PublishResult::Exists : PublishResult::Failed;
    }

    bool removeTemporary(const NativeName &name) const noexcept {
#ifdef _WIN32
        try {
            if(DeleteFileW((path_ + name).c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND) {
                return true;
            }
        }
        catch(...) {
        }
#else
        if(unlinkat(fd_, name.c_str(), 0) == 0 || errno == ENOENT) {
            return true;
        }
#endif
        std::fputs("Could not remove a temporary quality report file\n", stderr);
        return false;
    }

private:
#ifdef _WIN32
    NativeName path_;
#else
    int fd_ = -1;
#endif
};

struct Report {
    std::string name;
    NativeName  destination;
    NativeName  temporary;
    const char *error = nullptr;
};

class QualityReportOutput {
public:
    explicit QualityReportOutput(const char *outputDirectory) : path_(outputDirectory) {}

    ~QualityReportOutput() {
        if(file_) {
            std::fclose(file_);
        }
        for(const auto &report: reports_) {
            if(!report.temporary.empty()) {
                directory_.removeTemporary(report.temporary);
            }
        }
    }

    DownloadSummary download(const ob::DataAcquisitionDevice &device) {
        const auto receive = [](const char *name, ob_quality_report_packet_state state, const uint8_t *data,
                                uint32_t size, const char *detail, void *userData) {
            static_cast<QualityReportOutput *>(userData)->onPacket(name, state, data, size, detail);
        };
        lastProgress_ = std::chrono::steady_clock::now();
        device.startQualityReportExport(receive, this);
        try {
            std::unique_lock<std::mutex> lock(mutex_);
            while(!done_) {
                completed_.wait_until(lock, lastProgress_ + kExportIdleTimeout, [&] { return done_; });
                if(!done_ && std::chrono::steady_clock::now() >= lastProgress_ + kExportIdleTimeout) {
                    throw std::runtime_error("Quality report export made no progress for 2 minutes");
                }
            }
        }
        catch(...) {
            device.stopQualityReportExport();
            throw;
        }
        device.stopQualityReportExport();

        if(error_) {
            std::rethrow_exception(error_);
        }
        return publish();
    }

private:
    void onPacket(const char *name, ob_quality_report_packet_state state, const uint8_t *data, uint32_t size, const char *detail) {
        std::lock_guard<std::mutex> lock(mutex_);
        lastProgress_ = std::chrono::steady_clock::now();
        if(!error_) {
            try {
                switch(state) {
                case OB_QUALITY_REPORT_PACKET_BEGIN:
                    beginFile(name);
                    break;
                case OB_QUALITY_REPORT_PACKET_DATA:
                    if(file_ && std::fwrite(data, 1, size, file_) != size) {
                        std::fclose(file_);
                        file_ = nullptr;
                        discardFile("Could not write the quality report");
                    }
                    break;
                case OB_QUALITY_REPORT_PACKET_END:
                    if(file_) {
                        const int result = std::fclose(file_);
                        file_ = nullptr;
                        if(result != 0) {
                            discardFile("Could not close the quality report");
                        }
                    }
                    break;
                case OB_QUALITY_REPORT_PACKET_DONE:
                    openDirectory();
                    break;
                case OB_QUALITY_REPORT_PACKET_ERROR:
                    throw std::runtime_error(detail);
                }
            }
            catch(...) {
                error_ = std::current_exception();
            }
        }

        if(state == OB_QUALITY_REPORT_PACKET_DONE || state == OB_QUALITY_REPORT_PACKET_ERROR) {
            done_ = true;
            completed_.notify_one();
        }
    }

    void openDirectory() {
        if(!directoryOpened_) {
            directory_.open(path_);
            directoryOpened_ = true;
        }
    }

    void beginFile(const char *name) {
        openDirectory();
        reports_.emplace_back();
        auto &report = reports_.back();
        report.name = name;
        report.destination = nativeName(report.name);
        const auto destination = directory_.destinationState(report.destination);
        if(destination == DestinationState::Unavailable) {
            report.error = "Quality report target is a directory or cannot be accessed";
        }
        else if(destination == DestinationState::Missing) {
            const auto unique = (static_cast<uint64_t>(random_()) << 32) | random_();
            auto temporary = nativeName(".quality-report-" + std::to_string(unique) + ".tmp");
            file_ = directory_.createTemporary(temporary);
            if(file_) {
                report.temporary.swap(temporary);
            }
            else {
                report.error = "Could not create a temporary quality report";
            }
        }
    }

    void discardFile(const char *error) {
        auto &report = reports_.back();
        report.error = error;
        if(directory_.removeTemporary(report.temporary)) {
            report.temporary.clear();
        }
    }

    DownloadSummary publish() {
        DownloadSummary summary;
        for(auto &report: reports_) {
            auto outcome = PublishResult::Exists;
            if(report.error) {
                outcome = PublishResult::Failed;
            }
            else if(!report.temporary.empty()) {
                outcome = directory_.publish(report.temporary, report.destination);
                if(outcome == PublishResult::Failed) {
                    report.error = "Could not publish the quality report";
                }
            }
            if(!report.temporary.empty() && directory_.removeTemporary(report.temporary)) {
                report.temporary.clear();
            }

            switch(outcome) {
            case PublishResult::Saved:
                ++summary.downloaded;
                break;
            case PublishResult::Exists:
                ++summary.skipped;
                break;
            case PublishResult::Failed:
                ++summary.failed;
                std::cerr << report.name << ": " << report.error << '\n';
                break;
            }
        }
        return summary;
    }

    std::string path_;
    OutputDirectory directory_;
    std::vector<Report> reports_;
    std::random_device random_;
    std::FILE *file_ = nullptr;
    std::mutex mutex_;
    std::condition_variable completed_;
    std::chrono::steady_clock::time_point lastProgress_;
    std::exception_ptr error_;
    bool directoryOpened_ = false;
    bool done_ = false;
};}  // namespace quality_report

constexpr uint16_t kDeviceControlPort  = 8090;
constexpr char     kSetSyncModeUsage[] = "Usage: set-sync-mode <primary|secondary|secondary-synced|ntp-triggering>";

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
                 "  download-quality-reports <dir>  Export completed JSON reports into a local directory.\n"
                 "  schedule-after-ms <delay-ms>    Schedule exposure after a positive delay using the host clock.\n"
                 "                                  Example: schedule-after-ms 5000 (5 seconds from now)\n"
                 "  schedule-at-us <utc-epoch-us>   Schedule exposure at a future UTC time in Unix epoch microseconds.\n"
                 "                                  Use the same future timestamp on each device for a multi-device test.\n"
                 "  get-utc-tsf-anchor              Read the UTC-to-TSF offset after configuration.\n";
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

void validateCommand(const std::string &command, const char *input) {
    const bool readsOnly = command == "get-ip" || command == "get-interval" || command == "get-sync-mode"
                           || command == "get-voice-prompt-language" || command == "get-quality-inspection" || command == "get-wifi-enabled"
                           || command == "get-utc-tsf-anchor"
                           || command == "get-time-sync-mode";
    const bool needsValue = command == "set-ip" || command == "set-interval" || command == "set-sync-mode" || command == "set-voice-prompt-language"
                            || command == "schedule-after-ms" || command == "schedule-at-us" || command == "set-quality-inspection"
                            || command == "set-wifi-enabled"
                            || command == "download-quality-reports" || command == "set-time-sync-mode";
    if(!readsOnly && !needsValue) {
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
    if(readsOnly && input) {
        throw std::invalid_argument(command + " takes no value");
    }
    if(command == "set-quality-inspection" && std::string(input) != "on" && std::string(input) != "off") {
        throw std::invalid_argument("Usage: set-quality-inspection <on|off>");
    }
    if(command == "set-wifi-enabled" && std::string(input) != "on" && std::string(input) != "off") {
        throw std::invalid_argument("Usage: set-wifi-enabled <on|off>");
    }
    if(command == "download-quality-reports" && !*input) {
        throw std::invalid_argument("Usage: download-quality-reports <output-directory>");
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
    else if(command == "download-quality-reports") {
        quality_report::QualityReportOutput output(input);
        const auto summary = output.download(device);
        std::cout << "Downloaded: " << summary.downloaded << ", skipped: " << summary.skipped << ", failed: " << summary.failed << '\n';
        if(summary.failed != 0) {
            throw std::runtime_error("Quality report download did not save all requested files");
        }
        if(summary.downloaded == 0 && summary.skipped == 0) {
            std::cout << "No completed quality reports\n";
        }
    }
    else if(command == "get-utc-tsf-anchor") {
        const auto property = OB_STRUCT_UTC_TSF_ANCHOR;
        if(!device.isPropertySupported(property, OB_PERMISSION_READ) || device.isPropertySupported(property, OB_PERMISSION_WRITE)) {
            throw std::runtime_error("Expected a read-only Ego timing property for " + command);
        }

        const auto anchor = device.getUtcTsfAnchor();
        std::cout << "UTC/TSF offset: " << anchor.utcTsfOffset << " us\n";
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
        if(command == "download-quality-reports") {
            if(std::getline(tokens >> std::ws, value)) {
                const auto last = value.find_last_not_of(" \t\r");
                if(last != std::string::npos) {
                    value.resize(last + 1);
                }
                if(value.size() >= 2 && value.front() == '"' && value.back() == '"') {
                    value = value.substr(1, value.size() - 2);
                }
                input = value.c_str();
            }
        }
        else if(tokens >> value) {
            input = value.c_str();
        }
        if(command == "exit" && !input) {
            return;
        }
        try {
            if(tokens >> extra) {
                throw std::invalid_argument(command + " takes at most one value");
            }
            if(command == "download-quality-reports" && value.find('\0') != std::string::npos) {
                throw std::invalid_argument("Invalid quality report output directory");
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
    std::string outputDirectory;
    if(command == "download-quality-reports" && input) {
        outputDirectory = outputArgumentUtf8(input);
        input = outputDirectory.c_str();
    }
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
