#include "libobsensor/h/OmniBle.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#if defined(_MSC_VER)
#pragma comment(lib, "Dbghelp.lib")
#endif
#endif

namespace {

constexpr int kDefaultScanTimeoutMs = 5000;
constexpr int kDefaultConnectTimeoutMs = 5000;
constexpr char kFixedProtocolServiceUuid[] = "0000ffe0-0000-1000-8000-00805f9b34fb";
constexpr char kFixedProtocolCharacteristicUuid[] = "0000ff03-0000-1000-8000-00805f9b34fb";
constexpr char kA004CommandId[] = "A004";
constexpr char kA004CharacteristicUuid[] = "0000ff06-0000-1000-8000-00805f9b34fb";
constexpr char kWifiConfigCommandId[] = "A001";
constexpr size_t kProtocolCommandIdLength = 4;
constexpr size_t kWifiConfigResponseLength = kProtocolCommandIdLength + 1 + OMNIBLE_WIFI_REASON_FIELD_LENGTH;

// Language level: C++11. The standard optional type is C++17, so the CLI keeps
// presence wrapper; every use site only needs has-a-value plus read access.
template <typename T>
class Maybe {
public:
    Maybe() : valid_(false), value_() {}
    // Implicit on purpose: the call sites return a plain value on success, just
    // a minimal presence wrapper that only needs a presence check and a read.
    Maybe(const T& value) : valid_(true), value_(value) {}
    bool valid() const { return valid_; }
    const T& value() const { return value_; }
    const T& operator*() const { return value_; }
    const T* operator->() const { return &value_; }
private:
    bool valid_;
    T value_;
};
enum class WifiConfigState {
    Pending,
    Success,
    Failure,
};

std::mutex g_log_mutex;
std::ofstream g_log_file;
std::string g_log_path;
std::string g_session_tag;

std::string MakeTimestamp(const char* format) {
    const auto now = std::chrono::system_clock::now();
    const std::time_t now_time = std::chrono::system_clock::to_time_t(now);
    std::tm local_tm{};
#if defined(_WIN32)
    localtime_s(&local_tm, &now_time);
#else
    localtime_r(&now_time, &local_tm);
#endif

    char buffer[64] = {};
    if (std::strftime(buffer, sizeof(buffer), format, &local_tm) == 0) {
        return "time-format-error";
    }
    return std::string(buffer);
}

std::string MakeLogTimestamp() {
    const auto now = std::chrono::system_clock::now();
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

    std::ostringstream stream;
    stream << MakeTimestamp("%Y-%m-%d %H:%M:%S") << '.' << std::setw(3) << std::setfill('0') << millis.count();
    return stream.str();
}

std::string MakeSessionTag() {
    std::ostringstream stream;
    stream << MakeTimestamp("%Y%m%d_%H%M%S");
#if defined(_WIN32)
    stream << "_pid" << GetCurrentProcessId();
#endif
    return stream.str();
}

void EnsureLogFileInitialized() {
    static bool initialized = false;
    if (initialized) {
        return;
    }

    initialized = true;
    g_session_tag = MakeSessionTag();
    g_log_path = "OmniBleScanDemo.log";
    g_log_file.open(g_log_path, std::ios::app);
    if (g_log_file.is_open()) {
        g_log_file << "===== Session " << g_session_tag << " started at " << MakeTimestamp("%Y-%m-%d %H:%M:%S")
                   << " =====\n";
        g_log_file.flush();
    }
}

void WriteLog(const char* level, const std::string& message, bool echo_to_console = true) {
    EnsureLogFileInitialized();

    std::ostringstream stream;
    stream << "[" << MakeLogTimestamp() << "][" << level << "] " << message;
    const std::string line = stream.str();

    if (echo_to_console) {
        if (std::strcmp(level, "ERROR") == 0 || std::strcmp(level, "FATAL") == 0) {
            std::cerr << line << '\n';
        } else {
            std::cout << line << '\n';
        }
    }

    std::lock_guard<std::mutex> guard(g_log_mutex);
    if (g_log_file.is_open()) {
        g_log_file << line << '\n';
        g_log_file.flush();
    }
}

void LogInfo(const std::string& message, bool echo_to_console = true) {
    WriteLog("INFO", message, echo_to_console);
}

void LogWarning(const std::string& message, bool echo_to_console = true) {
    WriteLog("WARN", message, echo_to_console);
}

void LogError(const std::string& message, bool echo_to_console = true) {
    WriteLog("ERROR", message, echo_to_console);
}

const char* StatusToString(OmniBleStatus status) {
    switch (status) {
        case OMNIBLE_STATUS_OK:
            return "OK";
        case OMNIBLE_STATUS_INVALID_ARGUMENT:
            return "INVALID_ARGUMENT";
        case OMNIBLE_STATUS_ADAPTER_NOT_FOUND:
            return "ADAPTER_NOT_FOUND";
        case OMNIBLE_STATUS_DEVICE_NOT_FOUND:
            return "DEVICE_NOT_FOUND";
        case OMNIBLE_STATUS_NOT_CONNECTED:
            return "NOT_CONNECTED";
        case OMNIBLE_STATUS_BUFFER_TOO_SMALL:
            return "BUFFER_TOO_SMALL";
        case OMNIBLE_STATUS_BLUETOOTH_UNAVAILABLE:
            return "BLUETOOTH_UNAVAILABLE";
        case OMNIBLE_STATUS_OPERATION_FAILED:
            return "OPERATION_FAILED";
        case OMNIBLE_STATUS_TIMEOUT:
            return "TIMEOUT";
        case OMNIBLE_STATUS_PROTOCOL_ERROR:
            return "PROTOCOL_ERROR";
        case OMNIBLE_STATUS_REMOTE_ERROR:
            return "REMOTE_ERROR";
        case OMNIBLE_STATUS_NOT_CONFIGURED:
            return "NOT_CONFIGURED";
        default:
            return "UNKNOWN_STATUS";
    }
}

std::string FormatStatus(OmniBleStatus status) {
    std::ostringstream stream;
    stream << StatusToString(status) << "(" << static_cast<int>(status) << ")";
    return stream.str();
}

void PrintUsage() {
    std::cout << "Usage:\n"
              << "  OmniBleScanDemo [scan-timeout-ms]\n"
              << "\n"
              << "Workflow:\n"
              << "  1. Stream nearby BLE devices in real time\n"
              << "  2. Review the final connectable BLE device list\n"
              << "  3. Select a connectable BLE device\n"
              << "  4. Connect with OmniBle\n"
              << "  5. Test Wi-Fi scanning, Wi-Fi helpers, and wrist Bluetooth sync from the action menu\n";
}

Maybe<int> ParseScanTimeout(int argc, char** argv) {
    if (argc == 1) {
        return kDefaultScanTimeoutMs;
    }

    if (argc != 2) {
        return Maybe<int>();
    }

    char* end_ptr = nullptr;
    const long value = std::strtol(argv[1], &end_ptr, 10);
    if (end_ptr == nullptr || *end_ptr != '\0' || value <= 0 || value > std::numeric_limits<int>::max()) {
        return Maybe<int>();
    }

    return static_cast<int>(value);
}

std::string ReadLastError(OmniBleHandle handle) {
    size_t required_size = 0;
    omnible_get_last_error(handle, nullptr, 0, &required_size);
    if (required_size == 0) {
        return {};
    }

    std::vector<char> buffer(required_size, '\0');
    if (omnible_get_last_error(handle, buffer.data(), buffer.size(), &required_size) != OMNIBLE_STATUS_OK) {
        return "failed to retrieve error";
    }

    return std::string(buffer.data());
}

void LogApiResult(const std::string& api_name, OmniBleStatus status, OmniBleHandle handle = nullptr,
                  bool echo_to_console = false) {
    std::ostringstream stream;
    stream << api_name << " -> " << FormatStatus(status);
    if (handle != nullptr && status != OMNIBLE_STATUS_OK) {
        const std::string last_error = ReadLastError(handle);
        if (!last_error.empty()) {
            stream << ", last_error=" << last_error;
        }
    }

    if (status == OMNIBLE_STATUS_OK) {
        LogInfo(stream.str(), echo_to_console);
    } else if (status == OMNIBLE_STATUS_BUFFER_TOO_SMALL) {
        LogWarning(stream.str(), echo_to_console);
    } else {
        LogError(stream.str(), echo_to_console);
    }
}

void EnableLibraryDebugLogging() {
    const char* existing = std::getenv("OMNIBLE_DEBUG");
    if (existing == nullptr || existing[0] == '\0') {
#if defined(_WIN32)
        _putenv_s("OMNIBLE_DEBUG", "1");
#else
        setenv("OMNIBLE_DEBUG", "1", 0);
#endif
        LogInfo("Enabled OmniBle internal diagnostics with OMNIBLE_DEBUG=1.");
    } else {
        LogInfo(std::string("Using existing OMNIBLE_DEBUG=") + existing + ".");
    }

    const std::string log_path = g_log_path;
#if defined(_WIN32)
    _putenv_s("OMNIBLE_LOG_FILE", log_path.c_str());
#else
    setenv("OMNIBLE_LOG_FILE", log_path.c_str(), 1);
#endif
    LogInfo("Configured OmniBle internal log file: " + log_path + ".", false);
}

const char* CapabilityText(uint8_t enabled) {
    return enabled ? "yes" : "no";
}

Maybe<std::size_t> ReadSelection(const std::string& prompt, std::size_t max_index) {
    while (!std::cin.eof()) {
        std::cout << prompt << " (0-" << max_index << "): ";

        std::size_t selection = 0;
        std::cin >> selection;
        if (!std::cin) {
            LogWarning("Input stream closed while waiting for selection for prompt: " + prompt + ".", false);
            return Maybe<std::size_t>();
        }

        std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        if (selection <= max_index) {
            LogInfo(prompt + " selection=" + std::to_string(selection) + ".", false);
            return selection;
        }

        std::cout << "Invalid selection.\n";
        LogWarning(prompt + " received out-of-range selection=" + std::to_string(selection) + ".", false);
    }

    LogWarning("EOF reached while waiting for selection for prompt: " + prompt + ".", false);
    return Maybe<std::size_t>();
}

Maybe<std::string> ReadLine(const std::string& prompt) {
    std::cout << prompt << ": ";
    std::string value;
    if (!std::getline(std::cin, value)) {
        LogWarning("Input stream closed while waiting for line input for prompt: " + prompt + ".", false);
        return Maybe<std::string>();
    }

    LogInfo(prompt + " input length=" + std::to_string(value.size()) + ".", false);
    return value;
}

std::string NormalizeLowerTrim(std::string value) {
    auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

void PrintHex(const uint8_t* data, size_t size) {
    for (size_t index = 0; index < size; ++index) {
        if (index != 0) {
            std::cout << ' ';
        }
        std::cout << std::uppercase << std::hex << std::setw(2) << std::setfill('0')
                  << static_cast<int>(data[index]);
    }
    std::cout << std::dec << "\n";
}

std::string ParseProtocolTextField(const uint8_t* source, size_t source_size) {
    if (source == nullptr || source_size == 0) {
        return {};
    }

    size_t end = source_size;
    while (end > 0 && source[end - 1] == 0) {
        --end;
    }

    return std::string(reinterpret_cast<const char*>(source), reinterpret_cast<const char*>(source + end));
}

bool HasExpectedProtocolCommandId(const uint8_t* payload, size_t payload_size, const char* command_id) {
    return payload != nullptr && command_id != nullptr && payload_size >= kProtocolCommandIdLength &&
           std::memcmp(payload, command_id, kProtocolCommandIdLength) == 0;
}

std::string BuildBleDeviceLine(const OmniBleDeviceInfo& device) {
    std::ostringstream stream;
    stream << (device.device_name[0] != '\0' ? device.device_name : "<unnamed>") << " ["
           << (device.device_address[0] != '\0' ? device.device_address : "<no-address>") << "]"
           << " RSSI=" << device.rssi << " dBm"
           << " connectable=" << CapabilityText(device.is_connectable);
    return stream.str();
}

void SortBleDevicesByRssi(std::vector<OmniBleDeviceInfo>& devices) {
    std::sort(devices.begin(), devices.end(), [](const OmniBleDeviceInfo& lhs, const OmniBleDeviceInfo& rhs) {
        return lhs.rssi > rhs.rssi;
    });
}

void LogRealtimeScanResult(const OmniBleDeviceInfo* device, OmniBleScanEventType event_type, void* user_data) {
    (void)user_data;
    if (device == nullptr) {
        return;
    }

    const char* event_text = event_type == OMNIBLE_SCAN_EVENT_UPDATED ? "updated" : "found";
    LogInfo(std::string("Realtime scan ") + event_text + ": " + BuildBleDeviceLine(*device) + ".", true);
}

bool ScanBleDevices(OmniBleHandle handle, int timeout_ms, std::vector<OmniBleDeviceInfo>* out_devices) {
    if (handle == nullptr || out_devices == nullptr) {
        LogError("ScanBleDevices received null input handle or output vector.", false);
        return false;
    }

    const int effective_timeout = timeout_ms > 0 ? timeout_ms : kDefaultScanTimeoutMs;
    LogInfo("Starting realtime BLE scan. timeout_ms=" + std::to_string(effective_timeout) + ".");

    OmniBleDeviceInfo* scanned_devices = nullptr;
    size_t count = 0;
    OmniBleStatus status = omnible_scan_devices_realtime(handle, effective_timeout, LogRealtimeScanResult, nullptr,
                                                           &scanned_devices, &count);
    LogApiResult("omnible_scan_devices_realtime", status, handle);
    if (status != OMNIBLE_STATUS_OK) {
        LogError("Realtime BLE scan failed: " + ReadLastError(handle));
        out_devices->clear();
        return false;
    }

    if (scanned_devices != nullptr && count > 0) {
        out_devices->assign(scanned_devices, scanned_devices + count);
    } else {
        out_devices->clear();
    }
    omnible_free_memory(scanned_devices);
    LogInfo("Realtime BLE scan completed. final_device_count=" + std::to_string(count) + ".");
    return true;
}

bool PrintCharacteristics(OmniBleHandle handle) {
    size_t count = 0;
    OmniBleStatus status = omnible_list_characteristics(handle, nullptr, &count);
    LogApiResult("omnible_list_characteristics(count-only)", status, handle);
    if (status != OMNIBLE_STATUS_OK) {
        LogError("Failed to enumerate characteristics: " + ReadLastError(handle));
        return false;
    }

    std::vector<OmniBleCharacteristicInfo> characteristics(count);
    status = omnible_list_characteristics(handle, characteristics.data(), &count);
    LogApiResult("omnible_list_characteristics(fetch)", status, handle);
    if (status != OMNIBLE_STATUS_OK) {
        LogError("Failed to fetch characteristics: " + ReadLastError(handle));
        return false;
    }

    if (characteristics.empty()) {
        std::cout << "No characteristics were reported by the connected device.\n";
        return true;
    }

    std::cout << "Characteristics:\n";
    for (const auto& item : characteristics) {
        std::cout << "  service=" << item.service_uuid << ", characteristic=" << item.characteristic_uuid
                  << ", read=" << CapabilityText(item.can_read)
                  << ", write_request=" << CapabilityText(item.can_write_request)
                  << ", write_command=" << CapabilityText(item.can_write_command)
                  << ", notify=" << CapabilityText(item.can_notify)
                  << ", indicate=" << CapabilityText(item.can_indicate) << "\n";
    }

    return true;
}

bool ConnectToSelectedDevice(OmniBleHandle handle, const OmniBleDeviceInfo& device, int scan_timeout_ms) {
    LogInfo("ConnectToSelectedDevice target=" +
                std::string(device.device_name[0] != '\0' ? device.device_name : "<unnamed>") + " address=" +
                (device.device_address[0] != '\0' ? std::string(device.device_address) : "<no-address>") +
                " scan_timeout_ms=" + std::to_string(scan_timeout_ms) + ".",
            true);
    if (device.device_address[0] != '\0') {
        const OmniBleStatus status = omnible_connect_by_address(handle, device.device_address, scan_timeout_ms);
        LogApiResult("omnible_connect_by_address", status, handle);
        return status == OMNIBLE_STATUS_OK;
    }

    if (device.device_name[0] != '\0') {
        const OmniBleStatus status = omnible_connect_by_name(handle, device.device_name, scan_timeout_ms);
        LogApiResult("omnible_connect_by_name", status, handle);
        return status == OMNIBLE_STATUS_OK;
    }

    LogError("ConnectToSelectedDevice could not find usable address or name.", false);
    return false;
}

bool ConfirmConnection(OmniBleHandle handle, uint16_t* mtu) {
    if (handle == nullptr) {
        return false;
    }

    int connected = 0;
    const OmniBleStatus connected_status = omnible_is_connected(handle, &connected);
    LogApiResult("omnible_is_connected", connected_status, handle);
    if (connected_status != OMNIBLE_STATUS_OK || connected == 0) {
        LogError("Connection verification failed at is_connected stage.", false);
        return false;
    }

    if (mtu != nullptr) {
        *mtu = 0;
        const OmniBleStatus mtu_status = omnible_get_mtu(handle, mtu);
        LogApiResult("omnible_get_mtu", mtu_status, handle);
        if (mtu_status != OMNIBLE_STATUS_OK) {
            return false;
        }
    }

    return true;
}

bool ParseWifiConfigStatusPayload(const uint8_t* raw_response, size_t raw_response_size,
                                  OmniBleWifiConfigResponse* response, WifiConfigState* state,
                                  std::string* error_message) {
    if (response == nullptr || state == nullptr) {
        return false;
    }

    if (raw_response_size != kWifiConfigResponseLength) {
        if (error_message != nullptr) {
            *error_message = "The Wi-Fi provisioning response length is invalid. Expected " +
                             std::to_string(kWifiConfigResponseLength) + " bytes, received " +
                             std::to_string(raw_response_size) + ".";
        }
        return false;
    }

    if (!HasExpectedProtocolCommandId(raw_response, raw_response_size, kWifiConfigCommandId)) {
        if (error_message != nullptr) {
            *error_message = "The Wi-Fi provisioning response command ID is invalid.";
        }
        return false;
    }

    const uint8_t result = raw_response[kProtocolCommandIdLength];
    if (result != static_cast<uint8_t>('0') && result != static_cast<uint8_t>('1')) {
        if (error_message != nullptr) {
            *error_message = "The Wi-Fi provisioning response result field must be '0' or '1'.";
        }
        return false;
    }

    response->result = static_cast<uint8_t>(result - static_cast<uint8_t>('0'));
    const std::string reason =
        ParseProtocolTextField(raw_response + kProtocolCommandIdLength + 1, OMNIBLE_WIFI_REASON_FIELD_LENGTH);
    std::memset(response->reason, 0, sizeof(response->reason));
    if (!reason.empty()) {
        const size_t copy_size = std::min(reason.size(), sizeof(response->reason) - 1);
        std::memcpy(response->reason, reason.data(), copy_size);
    }

    if (response->result == 0) {
        *state = WifiConfigState::Success;
    } else if (NormalizeLowerTrim(response->reason) == "connecting") {
        *state = WifiConfigState::Pending;
    } else {
        *state = WifiConfigState::Failure;
    }

    return true;
}

void PrintWifiConfigStatus(const OmniBleWifiConfigResponse& response, WifiConfigState state) {
    if (state == WifiConfigState::Success) {
        std::cout << "Wi-Fi provisioning status received. transport=OK, device_state=success"
                  << ", reason=" << response.reason << "\n";
    } else if (state == WifiConfigState::Pending) {
        std::cout << "Wi-Fi provisioning status received. transport=OK, device_state=pending"
                  << ", reason=" << response.reason << "\n";
    } else {
        std::cerr << "Wi-Fi provisioning status received. transport=OK, device_state=failure"
                  << ", reason=" << response.reason << "\n";
    }
}

bool CheckWifiResultAndPrintResponse(OmniBleHandle handle) {
    uint8_t* raw_response = nullptr;
    size_t raw_response_size = 0;
    const OmniBleStatus status =
        omnible_read(handle, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid, &raw_response,
                       &raw_response_size);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Check Wi-Fi result failed: " << ReadLastError(handle) << "\n";
        return false;
    }

    if (raw_response_size == 0) {
        std::cout << "Wi-Fi provisioning status is empty.\n";
        omnible_free_memory(raw_response);
        return true;
    }

    std::cout << "Read " << raw_response_size << " bytes from " << kFixedProtocolServiceUuid << " / "
              << kFixedProtocolCharacteristicUuid << ":\n";
    PrintHex(raw_response, raw_response_size);

    OmniBleWifiConfigResponse response{};
    WifiConfigState state = WifiConfigState::Failure;
    std::string error_message;
    const bool parsed =
        ParseWifiConfigStatusPayload(raw_response, raw_response_size, &response, &state, &error_message);
    omnible_free_memory(raw_response);
    if (!parsed) {
        std::cerr << "Check Wi-Fi result failed: " << error_message << "\n";
        return false;
    }

    PrintWifiConfigStatus(response, state);
    return true;
}

bool ConfigureWifiAndPrintResponse(OmniBleHandle handle, const std::string& ssid, const std::string& password,
                                   int timeout_ms) {
    OmniBleWifiConfigResponse response{};
    const OmniBleStatus status =
        omnible_configure_wifi(handle, ssid.c_str(), password.c_str(), timeout_ms, &response);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Configure Wi-Fi transport/protocol failed: " << ReadLastError(handle) << "\n";
        return false;
    }

    if (response.result == 0) {
        std::cout << "Wi-Fi provisioning response received. transport=OK, device_result=success"
                  << ", reason=" << response.reason << "\n";
        return true;
    }

    std::cerr << "Wi-Fi provisioning response received. transport=OK, device_result=failure"
              << ", reason=" << response.reason << "\n";
    return false;
}

bool RequestIpAndPrintResponse(OmniBleHandle handle, int timeout_ms) {
    OmniBleIpResponse response{};
    const OmniBleStatus status = omnible_request_ip(handle, timeout_ms, &response);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Request IP failed: " << ReadLastError(handle) << "\n";
        return false;
    }

    if (response.result == OMNIBLE_IP_RESULT_SUCCESS) {
        std::cout << "IP response received. transport=OK, device_result=success"
                  << ", ip=" << response.ip << "\n";
        return true;
    }

    const char* device_result = "unknown";
    if (response.result == OMNIBLE_IP_RESULT_NOT_CONFIGURED) {
        device_result = "not_configured";
    } else if (response.result == OMNIBLE_IP_RESULT_CONFIGURING) {
        device_result = "configuring";
    } else if (response.result == OMNIBLE_IP_RESULT_CONFIGURE_FAILED) {
        device_result = "configure_failed";
    }

    std::cerr << "IP response received. transport=OK, device_result=" << device_result
              << ", reason=" << response.reason << "\n";
    return false;
}

bool ScanWifiAndPrintResults(OmniBleHandle handle, const std::string& ssid_prefix, uint16_t scan_time_seconds,
                             uint16_t fragment_size, int timeout_ms) {
    OmniBleWifiScanResult* results = nullptr;
    size_t result_count = 0;
    uint8_t device_status_code = 0;
    const int effective_timeout_ms = timeout_ms > 0 ? timeout_ms : (static_cast<int>(scan_time_seconds) + 10) * 1000;
    LogInfo("Starting Wi-Fi scan. ssid_prefix_length=" + std::to_string(ssid_prefix.size()) +
            ", scan_time_seconds=" + std::to_string(scan_time_seconds) +
            ", fragment_size=" + std::to_string(fragment_size) +
            ", timeout_ms=" + std::to_string(effective_timeout_ms) + ".");

    const OmniBleStatus status = omnible_scan_wifi(
        handle, ssid_prefix.empty() ? nullptr : ssid_prefix.c_str(), scan_time_seconds, fragment_size,
        effective_timeout_ms, &results, &result_count, &device_status_code);
    LogApiResult("omnible_scan_wifi", status, handle);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Wi-Fi scan failed: " << ReadLastError(handle);
        if (status == OMNIBLE_STATUS_REMOTE_ERROR) {
            std::cerr << " (device status=" << static_cast<unsigned int>(device_status_code) << ')';
        }
        std::cerr << "\n";
        return false;
    }

    std::cout << "Wi-Fi scan completed. Found " << result_count << " SSID(s)";
    if (!ssid_prefix.empty()) {
        std::cout << " matching prefix \"" << ssid_prefix << "\"";
    }
    std::cout << ".\n";
    for (size_t index = 0; index < result_count; ++index) {
        std::cout << "  [" << index << "] " << results[index].ssid << "\n";
    }

    omnible_free_memory(results);
    return true;
}

std::vector<uint8_t> BuildA004PayloadForDemo(const std::vector<std::string>& device_names) {
    size_t total_length = 1;  // Device Count field.
    for (const std::string& name : device_names) {
        total_length += 1 + name.size();
    }

    std::vector<uint8_t> payload(7 + total_length, 0);
    std::memcpy(payload.data(), kA004CommandId, kProtocolCommandIdLength);
    payload[4] = 0x01;
    payload[5] = static_cast<uint8_t>(total_length & 0xFFu);
    payload[6] = static_cast<uint8_t>((total_length >> 8) & 0xFFu);
    payload[7] = static_cast<uint8_t>(device_names.size());

    size_t offset = 8;
    for (const std::string& name : device_names) {
        payload[offset++] = static_cast<uint8_t>(name.size());
        std::memcpy(payload.data() + offset, name.data(), name.size());
        offset += name.size();
    }

    return payload;
}

Maybe<std::vector<std::string>> ReadWristBluetoothNamesForSync(
    const std::vector<OmniBleDeviceInfo>& scanned_devices) {
    if (scanned_devices.empty()) {
        std::cout << "No scanned devices are available for wrist sync selection.\n";
        return std::vector<std::string>{};
    }

    while (true) {
        std::cout << "Wrist Bluetooth sync writes one write request and treats write success as success.\n";
        std::cout << "Protocol constraints: device_count=1-" << OMNIBLE_A004_MAX_DEVICE_COUNT
                  << ", name_length=1-" << OMNIBLE_A004_DEVICE_NAME_MAX_LENGTH
                  << " bytes, max_required_mtu>=" << OMNIBLE_A004_REQUIRED_MTU
                  << " (largest possible frame).\n";
        std::cout << "Use the scan indices shown below. Multiple indices can be separated by spaces.\n";
        for (std::size_t index = 0; index < scanned_devices.size(); ++index) {
            std::cout << "  [" << index << "] " << BuildBleDeviceLine(scanned_devices[index]) << "\n";
        }

        auto raw_indices = ReadLine("Enter scan indices for wrist sync (leave empty to cancel)");
        if (!raw_indices.valid()) {
            return Maybe<std::vector<std::string>>();
        }

        std::istringstream stream(raw_indices.value());
        std::vector<std::size_t> selected_indices;
        std::string token;
        bool parse_failed = false;
        while (stream >> token) {
            char* end_ptr = nullptr;
            const unsigned long long parsed = std::strtoull(token.c_str(), &end_ptr, 10);
            if (end_ptr == nullptr || *end_ptr != '\0' || parsed >= scanned_devices.size()) {
                std::cout << "Invalid scan index: " << token << "\n";
                parse_failed = true;
                break;
            }

            selected_indices.push_back(static_cast<std::size_t>(parsed));
        }

        if (parse_failed) {
            continue;
        }

        if (selected_indices.empty()) {
            LogInfo("Wrist Bluetooth sync cancelled before selecting scan indices.", false);
            return std::vector<std::string>{};
        }

        if (selected_indices.size() > OMNIBLE_A004_MAX_DEVICE_COUNT) {
            std::cout << "Wrist sync supports at most " << OMNIBLE_A004_MAX_DEVICE_COUNT << " device names.\n";
            continue;
        }

        std::vector<std::string> device_names;
        device_names.reserve(selected_indices.size());
        bool device_name_invalid = false;
        for (std::size_t selected_index : selected_indices) {
            const std::string device_name = scanned_devices[selected_index].device_name;
            if (device_name.empty()) {
                std::cout << "Selected scan index [" << selected_index << "] has no device name and cannot be used.\n";
                device_name_invalid = true;
                break;
            }

            if (device_name.size() > OMNIBLE_A004_DEVICE_NAME_MAX_LENGTH) {
                std::cout << "Selected device name at index [" << selected_index << "] exceeds "
                          << OMNIBLE_A004_DEVICE_NAME_MAX_LENGTH << " bytes.\n";
                device_name_invalid = true;
                break;
            }

            device_names.push_back(device_name);
        }

        if (device_name_invalid) {
            continue;
        }

        return device_names;
    }
}

bool SyncWristBluetoothNamesAndPrintResponse(OmniBleHandle handle,
                                             const std::vector<OmniBleDeviceInfo>& scanned_devices) {
    auto device_names = ReadWristBluetoothNamesForSync(scanned_devices);
    if (!device_names.valid()) {
        return false;
    }

    if (device_names->empty()) {
        std::cout << "Wrist Bluetooth sync cancelled.\n";
        return true;
    }

    uint16_t mtu = 0;
    const OmniBleStatus mtu_status = omnible_get_mtu(handle, &mtu);
    LogApiResult("omnible_get_mtu(before wrist sync)", mtu_status, handle);
    const std::vector<uint8_t> payload = BuildA004PayloadForDemo(*device_names);
    const std::size_t required_mtu = payload.size() + 3;
    if (mtu_status == OMNIBLE_STATUS_OK) {
        std::cout << "Current MTU=" << mtu << ", current_payload_required_mtu>=" << required_mtu
                  << ", max_required_mtu>=" << OMNIBLE_A004_REQUIRED_MTU << "\n";
    }

    std::cout << "Syncing " << device_names->size() << " wrist Bluetooth name(s):\n";
    for (std::size_t index = 0; index < device_names->size(); ++index) {
        std::cout << "  [" << index << "] " << (*device_names)[index] << "\n";
    }

    std::cout << "Wrist sync write payload to " << kFixedProtocolServiceUuid << " / " << kA004CharacteristicUuid << " ("
              << payload.size() << " bytes):\n";
    PrintHex(payload.data(), payload.size());

    std::vector<const char*> name_ptrs;
    name_ptrs.reserve(device_names->size());
    for (const std::string& name : *device_names) {
        name_ptrs.push_back(name.c_str());
    }

    const OmniBleStatus status =
        omnible_sync_wrist_bluetooth_names(handle, name_ptrs.data(), name_ptrs.size());
    LogApiResult("omnible_sync_wrist_bluetooth_names", status, handle);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Wrist Bluetooth sync failed: " << ReadLastError(handle) << "\n";
        return false;
    }

    std::cout << "Wrist Bluetooth sync succeeded. transport=OK, write=accepted"
              << ", device_count=" << device_names->size() << "\n";
    return true;
}

void PrintActionMenu() {
    std::cout << "\nActions:\n"
              << "  [0] Disconnect and exit\n"
              << "  [1] Configure Wi-Fi\n"
              << "  [2] Check Wi-Fi result\n"
              << "  [3] Request IP\n"
              << "  [4] List characteristics\n"
              << "  [5] Sync wrist Bluetooth names\n"
              << "  [6] Scan Wi-Fi\n";
}

bool RunInteractiveMenu(OmniBleHandle handle, const std::vector<OmniBleDeviceInfo>& scanned_devices) {
    while (true) {
        PrintActionMenu();
        auto selection = ReadSelection("Select action", 6);
        if (!selection.valid()) {
            return false;
        }

        if (selection.value() == 0) {
            return true;
        }

        if (selection.value() == 1) {
            auto ssid = ReadLine("Enter Wi-Fi SSID");
            if (!ssid.valid()) {
                return false;
            }

            auto password = ReadLine("Enter Wi-Fi password (leave empty for open network)");
            if (!password.valid()) {
                return false;
            }

            (void)ConfigureWifiAndPrintResponse(handle, ssid.value(), password.value(), 0);
            continue;
        }

        if (selection.value() == 2) {
            (void)CheckWifiResultAndPrintResponse(handle);
            continue;
        }

        if (selection.value() == 3) {
            (void)RequestIpAndPrintResponse(handle, 0);
            continue;
        }

        if (selection.value() == 4) {
            (void)PrintCharacteristics(handle);
            continue;
        }

        if (selection.value() == 5) {
            (void)SyncWristBluetoothNamesAndPrintResponse(handle, scanned_devices);
            continue;
        }

        auto ssid_prefix = ReadLine("Enter SSID prefix (leave empty for all SSIDs)");
        if (!ssid_prefix.valid()) {
            return false;
        }

        auto scan_time_text = ReadLine("Enter scan time in seconds (leave empty for 2)");
        if (!scan_time_text.valid()) {
            return false;
        }

        uint16_t scan_time_seconds = OMNIBLE_A003_DEFAULT_SCAN_TIME_SECONDS;
        if (!scan_time_text->empty()) {
            char* end_ptr = nullptr;
            const long parsed = std::strtol(scan_time_text->c_str(), &end_ptr, 10);
            if (end_ptr == nullptr || *end_ptr != '\0' || parsed < 1 || parsed > 60) {
                std::cout << "Invalid scan time. Use 1-60 seconds.\n";
                continue;
            }
            scan_time_seconds = static_cast<uint16_t>(parsed);
        }

        auto fragment_size_text = ReadLine("Enter fragment size in bytes (leave empty for 64)");
        if (!fragment_size_text.valid()) {
            return false;
        }

        uint16_t fragment_size = OMNIBLE_A003_FRAGMENT_SIZE;
        if (!fragment_size_text->empty()) {
            char* end_ptr = nullptr;
            const long parsed = std::strtol(fragment_size_text->c_str(), &end_ptr, 10);
            if (end_ptr == nullptr || *end_ptr != '\0' || parsed < 8 || parsed > 509) {
                std::cout << "Invalid fragment size. Use 8-509 bytes.\n";
                continue;
            }
            fragment_size = static_cast<uint16_t>(parsed);
        }

        auto timeout_text = ReadLine("Enter timeout_ms (leave empty for scan time + 10000)");
        if (!timeout_text.valid()) {
            return false;
        }

        int timeout_ms = 0;
        if (!timeout_text->empty()) {
            char* end_ptr = nullptr;
            const long parsed = std::strtol(timeout_text->c_str(), &end_ptr, 10);
            if (end_ptr == nullptr || *end_ptr != '\0' || parsed < 0 ||
                parsed > std::numeric_limits<int>::max()) {
                std::cout << "Invalid timeout.\n";
                continue;
            }
            timeout_ms = static_cast<int>(parsed);
        }

        (void)ScanWifiAndPrintResults(handle, ssid_prefix.value(), scan_time_seconds, fragment_size, timeout_ms);
    }
}

#if defined(_WIN32)
std::string WideToUtf8(const std::wstring& value) {
    if (value.empty()) {
        return {};
    }

    const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0,
                                         nullptr, nullptr);
    if (size <= 0) {
        return {};
    }

    std::string utf8(static_cast<std::size_t>(size), '\0');
    const int written =
        // std::string::data() is writable only from C++17; take the first element
        // address so the demo keeps compiling at C++11.
        WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), &utf8[0], size, nullptr,
                            nullptr);
    if (written <= 0) {
        return {};
    }

    return utf8;
}

std::string FormatWindowsErrorCode(DWORD error_code) {
    std::ostringstream stream;
    stream << "0x" << std::uppercase << std::hex << error_code << std::dec;
    return stream.str();
}

std::string FormatWindowsErrorMessage(DWORD error_code) {
    LPWSTR buffer = nullptr;
    const DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                            FORMAT_MESSAGE_IGNORE_INSERTS,
                                        nullptr, error_code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::wstring message;
    if (length != 0 && buffer != nullptr) {
        message.assign(buffer, length);
        LocalFree(buffer);
    }

    std::string utf8 = WideToUtf8(message);
    while (!utf8.empty() && (utf8.back() == '\r' || utf8.back() == '\n' || utf8.back() == ' ')) {
        utf8.pop_back();
    }
    if (utf8.empty()) {
        utf8 = "unknown-windows-error";
    }
    return utf8;
}

std::string GetCrashDumpPath() {
    EnsureLogFileInitialized();
    return "OmniBleScanDemo_" + g_session_tag + ".dmp";
}

void WriteCrashDump(EXCEPTION_POINTERS* exception_pointers) {
    if (exception_pointers == nullptr) {
        LogError("Crash dump generation skipped because exception pointers were null.");
        return;
    }

    const std::string dump_path = GetCrashDumpPath();
    HANDLE dump_file = CreateFileA(dump_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
    if (dump_file == INVALID_HANDLE_VALUE) {
        const DWORD error_code = GetLastError();
        LogError("Failed to create crash dump file " + dump_path + ". error=" +
                 FormatWindowsErrorCode(error_code) + " " + FormatWindowsErrorMessage(error_code));
        return;
    }

    MINIDUMP_EXCEPTION_INFORMATION dump_info{};
    dump_info.ThreadId = GetCurrentThreadId();
    dump_info.ExceptionPointers = exception_pointers;
    dump_info.ClientPointers = FALSE;

    const BOOL success =
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump_file,
                          static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules |
                                                     MiniDumpWithIndirectlyReferencedMemory),
                          &dump_info, nullptr, nullptr);
    const DWORD error_code = success ? ERROR_SUCCESS : GetLastError();
    CloseHandle(dump_file);

    if (success) {
        LogError("Crash dump written to " + dump_path + ".");
    } else {
        LogError("MiniDumpWriteDump failed for " + dump_path + ". error=" +
                 FormatWindowsErrorCode(error_code) + " " + FormatWindowsErrorMessage(error_code));
    }
}

LONG WINAPI UnhandledExceptionLogger(EXCEPTION_POINTERS* exception_pointers) {
    DWORD code = 0;
    void* address = nullptr;
    if (exception_pointers != nullptr && exception_pointers->ExceptionRecord != nullptr) {
        code = exception_pointers->ExceptionRecord->ExceptionCode;
        address = exception_pointers->ExceptionRecord->ExceptionAddress;
    }

    std::ostringstream stream;
    stream << "Unhandled exception captured. code=" << FormatWindowsErrorCode(code) << ", address=" << address << ".";
    LogError(stream.str());
    WriteCrashDump(exception_pointers);
    return EXCEPTION_EXECUTE_HANDLER;
}

#endif

void TerminateLogger() {
    LogError("std::terminate invoked.");
    std::abort();
}

void InstallCrashDiagnostics() {
#if defined(_WIN32)
    SetUnhandledExceptionFilter(UnhandledExceptionLogger);
    LogInfo("Installed Windows unhandled exception filter.", false);
#endif
    std::set_terminate(TerminateLogger);
}

}  // namespace

int main(int argc, char** argv) {
#if defined(_WIN32)
    // Scan results are raw UTF-8; switch the console to UTF-8 so Chinese SSIDs render
    // instead of being interpreted with the legacy ANSI codepage.
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    EnsureLogFileInitialized();
    InstallCrashDiagnostics();
    EnableLibraryDebugLogging();
    LogInfo("OmniBleScanDemo starting. argc=" + std::to_string(argc) + ".");
    LogInfo("Log file path: " + g_log_path + ".");

    const auto scan_timeout_ms = ParseScanTimeout(argc, argv);
    if (!scan_timeout_ms.valid()) {
        LogError("Failed to parse scan timeout from command line.");
        PrintUsage();
        return EXIT_FAILURE;
    }
    LogInfo("Parsed scan timeout: " + std::to_string(scan_timeout_ms.value()) + " ms.");

    OmniBleHandle handle = nullptr;
    const OmniBleStatus create_status = omnible_create(&handle);
    LogApiResult("omnible_create", create_status, nullptr, false);
    if (create_status != OMNIBLE_STATUS_OK) {
        LogError("Failed to create OmniBle session.");
        return EXIT_FAILURE;
    }
    LogInfo("OmniBle session created successfully.", false);

    auto cleanup = [&handle]() {
        if (handle != nullptr) {
            LogInfo("Cleanup started.", false);
            const OmniBleStatus disconnect_status = omnible_disconnect(handle);
            LogApiResult("omnible_disconnect", disconnect_status, handle);
            omnible_destroy(handle);
            LogInfo("omnible_destroy completed.", false);
            handle = nullptr;
        }
    };

    try {
        std::vector<OmniBleDeviceInfo> all_ble_devices;
        LogInfo("Starting BLE scan workflow.");
        if (!ScanBleDevices(handle, scan_timeout_ms.value(), &all_ble_devices)) {
            cleanup();
            return EXIT_FAILURE;
        }
        LogInfo("BLE scan returned " + std::to_string(all_ble_devices.size()) + " devices.");
        for (std::size_t index = 0; index < all_ble_devices.size(); ++index) {
            LogInfo("BLE device[" + std::to_string(index) + "] " + BuildBleDeviceLine(all_ble_devices[index]) + ".",
                    false);
        }

        std::vector<OmniBleDeviceInfo> connectable_ble_devices;
        connectable_ble_devices.reserve(all_ble_devices.size());
        for (const auto& device : all_ble_devices) {
            if (device.is_connectable != 0) {
                connectable_ble_devices.push_back(device);
            }
        }

        SortBleDevicesByRssi(connectable_ble_devices);

        std::vector<OmniBleDeviceInfo> selectable_ble_devices = connectable_ble_devices;

        if (all_ble_devices.empty()) {
            std::cout << "No BLE devices were found.\n";
            cleanup();
            return EXIT_FAILURE;
        }

        if (selectable_ble_devices.empty()) {
            std::cout << "No BLE devices were available for selection.\n";
            cleanup();
            return EXIT_SUCCESS;
        }

        if (connectable_ble_devices.empty()) {
            std::cout << "No connectable BLE devices were found.\n";
            cleanup();
            return EXIT_SUCCESS;
        }

        std::cout << "\nConnectable BLE devices:\n";
        for (std::size_t index = 0; index < selectable_ble_devices.size(); ++index) {
            std::cout << "  [" << index << "] " << BuildBleDeviceLine(selectable_ble_devices[index]) << "\n";
        }

        auto selection = ReadSelection("Select BLE device", selectable_ble_devices.size() - 1);
        if (!selection.valid()) {
            LogWarning("No BLE selection received; exiting.");
            cleanup();
            return EXIT_FAILURE;
        }

        const auto& selected_device = selectable_ble_devices[selection.value()];
        std::cout << "Connecting to " << BuildBleDeviceLine(selected_device)
                  << ". OmniBle will reuse the recent scan results when possible before connecting.\n";
        if (!ConnectToSelectedDevice(handle, selected_device, kDefaultConnectTimeoutMs)) {
            LogError("Connect failed: " + ReadLastError(handle));
            cleanup();
            return EXIT_FAILURE;
        }

        uint16_t mtu = 0;
        if (!ConfirmConnection(handle, &mtu)) {
            LogError("Connect verification failed: " + ReadLastError(handle));
            cleanup();
            return EXIT_FAILURE;
        }
        LogInfo("Connection verified successfully. MTU=" + std::to_string(mtu) + ".");

        std::cout << "Connected successfully. MTU=" << mtu << "\n";

        if (!PrintCharacteristics(handle)) {
            cleanup();
            return EXIT_FAILURE;
        }

        const bool exited_cleanly = RunInteractiveMenu(handle, selectable_ble_devices);
        LogInfo(std::string("Interactive menu finished. exited_cleanly=") + (exited_cleanly ? "true" : "false") + ".");
        cleanup();
        return exited_cleanly ? EXIT_SUCCESS : EXIT_FAILURE;
    } catch (const std::exception& ex) {
        LogError(std::string("OmniBleScanDemo failed with std::exception: ") + ex.what());
        cleanup();
        return EXIT_FAILURE;
    }
}
