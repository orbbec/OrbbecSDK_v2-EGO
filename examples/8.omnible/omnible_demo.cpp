#include "libobsensor/h/OmniBle.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <limits>
#include <string>
#include <thread>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

enum class DemoAction {
    Scan,
    ScanWifi,
    List,
    Stress,
    StressConfigureWifi,
    StressScanWifi,
    Read,
    WriteRequest,
    WriteCommand,
    WriteRequestPollRead,
    WriteRequestRead,
    WriteCommandPollRead,
    WriteCommandRead,
    WriteRequestNotify,
    WriteCommandNotify,
    WriteRequestNotifyLate,
    WriteCommandNotifyLate,
    ConfigureWifi,
    ConfigureWifiRequestIp,
    ConfigureWifiStart,
    ConfigureWifiNotify,
    CheckWifiResult,
    RequestIp,
};

constexpr int kDefaultNotificationTimeoutMs = 5000;
constexpr int kDefaultReadPollTimeoutMs = 5000;
constexpr int kDefaultWifiWorkflowTimeoutMs = 30000;
constexpr int kDefaultWifiScanTimeoutMs = 12000;
constexpr int kDefaultScanTimeoutMs = 5000;
constexpr int kDefaultConnectTimeoutMs = 5000;
constexpr int kReadPollIntervalMs = 100;
constexpr char kFixedProtocolServiceUuid[] = "0000ffe0-0000-1000-8000-00805f9b34fb";
constexpr char kFixedProtocolCharacteristicUuid[] = "0000ff03-0000-1000-8000-00805f9b34fb";
constexpr char kWifiConfigCommandId[] = "A001";
constexpr char kRequestIpCommandId[] = "A002";
constexpr size_t kProtocolCommandIdLength = 4;
constexpr size_t kWifiConfigRequestLength =
    kProtocolCommandIdLength + OMNIBLE_WIFI_SSID_FIELD_LENGTH + OMNIBLE_WIFI_PASSWORD_FIELD_LENGTH;
constexpr size_t kWifiConfigResponseLength = kProtocolCommandIdLength + 1 + OMNIBLE_WIFI_REASON_FIELD_LENGTH;
constexpr size_t kRequestIpRequestLength = kProtocolCommandIdLength;
constexpr size_t kRequestIpResponseLength = kProtocolCommandIdLength + 1 + OMNIBLE_IP_FIELD_LENGTH;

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

void PrintUsage() {
    std::cout << "Usage:\n"
              << "  OmniBleDemo --scan [timeout_ms]\n"
              << "  OmniBleDemo --parallel [scan_timeout_ms] [connect_timeout_ms]\n"
              << "  OmniBleDemo --name <device-name>\n"
              << "  OmniBleDemo --address <device-address>\n"
              << "  OmniBleDemo --name <device-name> --read <service_uuid> <characteristic_uuid>\n"
              << "  OmniBleDemo --address <device-address> --read <service_uuid> <characteristic_uuid>\n"
              << "  OmniBleDemo --name <device-name> --write-request <service_uuid> <characteristic_uuid> <hex>\n"
              << "  OmniBleDemo --address <device-address> --write-request <service_uuid> <characteristic_uuid> <hex>\n"
              << "  OmniBleDemo --name <device-name> --write-command <service_uuid> <characteristic_uuid> <hex>\n"
              << "  OmniBleDemo --address <device-address> --write-command <service_uuid> <characteristic_uuid> <hex>\n"
              << "  OmniBleDemo --name <device-name> --write-request-poll-read <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-request-poll-read <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-request-poll-read <write_service_uuid> <write_characteristic_uuid> <hex> <read_service_uuid> <read_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-request-poll-read <write_service_uuid> <write_characteristic_uuid> <hex> <read_service_uuid> <read_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-request-read <service_uuid> <characteristic_uuid> <hex> [delay_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-request-read <service_uuid> <characteristic_uuid> <hex> [delay_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-request-read <write_service_uuid> <write_characteristic_uuid> <hex> <read_service_uuid> <read_characteristic_uuid> [delay_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-request-read <write_service_uuid> <write_characteristic_uuid> <hex> <read_service_uuid> <read_characteristic_uuid> [delay_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-command-poll-read <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-command-poll-read <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-command-poll-read <write_service_uuid> <write_characteristic_uuid> <hex> <read_service_uuid> <read_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-command-poll-read <write_service_uuid> <write_characteristic_uuid> <hex> <read_service_uuid> <read_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-command-read <service_uuid> <characteristic_uuid> <hex> [delay_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-command-read <service_uuid> <characteristic_uuid> <hex> [delay_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-command-read <write_service_uuid> <write_characteristic_uuid> <hex> <read_service_uuid> <read_characteristic_uuid> [delay_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-command-read <write_service_uuid> <write_characteristic_uuid> <hex> <read_service_uuid> <read_characteristic_uuid> [delay_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-request-notify <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-request-notify <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-request-notify <write_service_uuid> <write_characteristic_uuid> <hex> <notify_service_uuid> <notify_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-request-notify <write_service_uuid> <write_characteristic_uuid> <hex> <notify_service_uuid> <notify_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-command-notify <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-command-notify <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-command-notify <write_service_uuid> <write_characteristic_uuid> <hex> <notify_service_uuid> <notify_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-command-notify <write_service_uuid> <write_characteristic_uuid> <hex> <notify_service_uuid> <notify_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-request-notify-late <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-request-notify-late <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-request-notify-late <write_service_uuid> <write_characteristic_uuid> <hex> <notify_service_uuid> <notify_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-request-notify-late <write_service_uuid> <write_characteristic_uuid> <hex> <notify_service_uuid> <notify_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-command-notify-late <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-command-notify-late <service_uuid> <characteristic_uuid> <hex> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --write-command-notify-late <write_service_uuid> <write_characteristic_uuid> <hex> <notify_service_uuid> <notify_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --write-command-notify-late <write_service_uuid> <write_characteristic_uuid> <hex> <notify_service_uuid> <notify_characteristic_uuid> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --configure-wifi <ssid> <password> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --configure-wifi <ssid> <password> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --configure-wifi-request-ip <ssid> <password> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --configure-wifi-request-ip <ssid> <password> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --configure-wifi-start <ssid> <password>\n"
              << "  OmniBleDemo --address <device-address> --configure-wifi-start <ssid> <password>\n"
              << "  OmniBleDemo --name <device-name> --configure-wifi-notify <ssid> <password> [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --configure-wifi-notify <ssid> <password> [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --check-wifi-result\n"
              << "  OmniBleDemo --address <device-address> --check-wifi-result\n"
              << "  OmniBleDemo --name <device-name> --request-ip [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --request-ip [timeout_ms]\n"
              << "  OmniBleDemo --name <device-name> --scan-wifi [ssid-prefix] [timeout_ms]\n"
              << "  OmniBleDemo --address <device-address> --scan-wifi [ssid-prefix] [timeout_ms]\n"
              << "    Use \"\" as ssid-prefix to set only timeout_ms.\n"
              << "  OmniBleDemo --address <device-address> --stress <rounds> [delay_ms]\n"
              << "  OmniBleDemo --address <device-address> --stress-configure-wifi <ssid> <password> <rounds> [timeout_ms] [delay_ms]\n"
              << "  OmniBleDemo --address <device-address> --stress-scan-wifi <rounds> [timeout_ms] [delay_ms]\n"
              << "\n"
              << "Examples:\n"
              << "  OmniBleDemo --scan 3000\n"
              << "  OmniBleDemo --name MyDevice --read 0000fff0-0000-1000-8000-00805f9b34fb "
                 "0000fff1-0000-1000-8000-00805f9b34fb\n"
              << "  OmniBleDemo --address AA:BB:CC:DD:EE:FF --write-request "
                 "0000fff0-0000-1000-8000-00805f9b34fb 0000fff2-0000-1000-8000-00805f9b34fb 01020304\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --write-request-poll-read "
                 "0000ffe0-0000-1000-8000-00805f9b34fb 0000ff03-0000-1000-8000-00805f9b34fb 01 5000\n"
              << "  OmniBleDemo --address AA:BB:CC:DD:EE:FF --write-request-read "
                 "0000fff0-0000-1000-8000-00805f9b34fb 0000fff2-0000-1000-8000-00805f9b34fb 01020304 "
                 "0000fff0-0000-1000-8000-00805f9b34fb 0000fff1-0000-1000-8000-00805f9b34fb 200\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --write-request-notify "
                 "0000ffe0-0000-1000-8000-00805f9b34fb 0000ff01-0000-1000-8000-00805f9b34fb 01 "
                 "0000ffe0-0000-1000-8000-00805f9b34fb 0000ff03-0000-1000-8000-00805f9b34fb 10000\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --write-request-notify-late "
                 "0000ffe0-0000-1000-8000-00805f9b34fb 0000ff03-0000-1000-8000-00805f9b34fb 01 10000\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --configure-wifi MyWiFi MyPassword 10000\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --configure-wifi-request-ip MyWiFi MyPassword 30000\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --configure-wifi-start MyWiFi MyPassword\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --configure-wifi-notify MyWiFi MyPassword 30000\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --check-wifi-result\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --request-ip 10000\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --scan-wifi\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --scan-wifi Office 10000\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --stress 1000 100\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --stress-configure-wifi MyWiFi MyPassword 1000 30000 100\n"
              << "  OmniBleDemo --address BE:EF:BE:EF:FC:84 --stress-scan-wifi 1000 12000 100\n";
}

const char* CapabilityText(uint8_t enabled) {
    return enabled ? "yes" : "no";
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

bool ParseHexPayload(const std::string& text, std::vector<uint8_t>* out_payload) {
    if (out_payload == nullptr) {
        return false;
    }

    std::string cleaned;
    cleaned.reserve(text.size());

    for (unsigned char ch : text) {
        if (std::isspace(ch)) {
            continue;
        }
        cleaned.push_back(static_cast<char>(ch));
    }

    if (cleaned.rfind("0x", 0) == 0 || cleaned.rfind("0X", 0) == 0) {
        cleaned.erase(0, 2);
    }

    if (cleaned.empty() || (cleaned.size() % 2) != 0) {
        return false;
    }

    out_payload->clear();
    out_payload->reserve(cleaned.size() / 2);

    for (size_t index = 0; index < cleaned.size(); index += 2) {
        const unsigned char high = static_cast<unsigned char>(cleaned[index]);
        const unsigned char low = static_cast<unsigned char>(cleaned[index + 1]);
        if (!std::isxdigit(high) || !std::isxdigit(low)) {
            return false;
        }

        const std::string byte_text = cleaned.substr(index, 2);
        char* end_ptr = nullptr;
        const unsigned long value = std::strtoul(byte_text.c_str(), &end_ptr, 16);
        if (end_ptr == nullptr || *end_ptr != '\0' || value > 0xFFUL) {
            return false;
        }

        out_payload->push_back(static_cast<uint8_t>(value));
    }

    return true;
}

bool PrintCharacteristics(OmniBleHandle handle) {
    size_t count = 0;
    OmniBleStatus status = omnible_list_characteristics(handle, nullptr, &count);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Failed to enumerate characteristics: " << ReadLastError(handle) << "\n";
        return false;
    }

    std::vector<OmniBleCharacteristicInfo> characteristics(count);
    status = omnible_list_characteristics(handle, characteristics.data(), &count);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Failed to fetch characteristics: " << ReadLastError(handle) << "\n";
        return false;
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

bool ParseInteger(const char* text, int* value) {
    if (text == nullptr || value == nullptr) {
        return false;
    }

    char* end_ptr = nullptr;
    const long parsed = std::strtol(text, &end_ptr, 10);
    if (end_ptr == nullptr || *end_ptr != '\0' || parsed <= 0 || parsed > INT32_MAX) {
        return false;
    }

    *value = static_cast<int>(parsed);
    return true;
}

bool ParseNonNegativeInteger(const char* text, int* value) {
    if (text == nullptr || value == nullptr) {
        return false;
    }

    char* end_ptr = nullptr;
    const long parsed = std::strtol(text, &end_ptr, 10);
    if (end_ptr == nullptr || *end_ptr != '\0' || parsed < 0 || parsed > INT32_MAX) {
        return false;
    }

    *value = static_cast<int>(parsed);
    return true;
}

bool CopyTextToProtocolField(const std::string& text, uint8_t* destination, size_t destination_size) {
    if (destination == nullptr || text.size() > destination_size) {
        return false;
    }

    std::memset(destination, 0, destination_size);
    if (!text.empty()) {
        std::memcpy(destination, text.data(), text.size());
    }
    return true;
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

bool IsWindowsGattAccessDeniedFallbackError(const std::string& error_text) {
    return error_text.find("Windows fallback failed to enumerate GATT characteristics. Status: AccessDenied") !=
           std::string::npos;
}

bool ParseWriteReadArguments(int argc, char** argv, std::string* service_uuid, std::string* characteristic_uuid,
                             std::vector<uint8_t>* out_payload, std::string* response_service_uuid,
                             std::string* response_characteristic_uuid, int* response_delay_ms) {
    if (argc != 7 && argc != 8 && argc != 9 && argc != 10 || service_uuid == nullptr ||
        characteristic_uuid == nullptr || out_payload == nullptr || response_service_uuid == nullptr ||
        response_characteristic_uuid == nullptr || response_delay_ms == nullptr) {
        return false;
    }

    *service_uuid = argv[4];
    *characteristic_uuid = argv[5];
    if (!ParseHexPayload(argv[6], out_payload)) {
        return false;
    }

    *response_service_uuid = *service_uuid;
    *response_characteristic_uuid = *characteristic_uuid;
    *response_delay_ms = 0;

    if (argc == 8) {
        return ParseNonNegativeInteger(argv[7], response_delay_ms);
    }

    if (argc >= 9) {
        *response_service_uuid = argv[7];
        *response_characteristic_uuid = argv[8];
    }

    if (argc == 10) {
        return ParseNonNegativeInteger(argv[9], response_delay_ms);
    }

    return true;
}

bool ParseWritePollReadArguments(int argc, char** argv, std::string* service_uuid, std::string* characteristic_uuid,
                                 std::vector<uint8_t>* out_payload, std::string* response_service_uuid,
                                 std::string* response_characteristic_uuid, int* response_timeout_ms) {
    if ((argc != 7 && argc != 8 && argc != 9 && argc != 10) || service_uuid == nullptr ||
        characteristic_uuid == nullptr || out_payload == nullptr || response_service_uuid == nullptr ||
        response_characteristic_uuid == nullptr || response_timeout_ms == nullptr) {
        return false;
    }

    *service_uuid = argv[4];
    *characteristic_uuid = argv[5];
    if (!ParseHexPayload(argv[6], out_payload)) {
        return false;
    }

    *response_service_uuid = *service_uuid;
    *response_characteristic_uuid = *characteristic_uuid;
    *response_timeout_ms = kDefaultReadPollTimeoutMs;

    if (argc == 8) {
        return ParseInteger(argv[7], response_timeout_ms);
    }

    if (argc >= 9) {
        *response_service_uuid = argv[7];
        *response_characteristic_uuid = argv[8];
    }

    if (argc == 10) {
        return ParseInteger(argv[9], response_timeout_ms);
    }

    return true;
}

bool ParseWriteNotifyArguments(int argc, char** argv, std::string* service_uuid, std::string* characteristic_uuid,
                               std::vector<uint8_t>* out_payload, std::string* notify_service_uuid,
                               std::string* notify_characteristic_uuid, int* notification_timeout_ms) {
    if ((argc != 7 && argc != 8 && argc != 9 && argc != 10) || service_uuid == nullptr ||
        characteristic_uuid == nullptr || out_payload == nullptr || notify_service_uuid == nullptr ||
        notify_characteristic_uuid == nullptr || notification_timeout_ms == nullptr) {
        return false;
    }

    *service_uuid = argv[4];
    *characteristic_uuid = argv[5];
    if (!ParseHexPayload(argv[6], out_payload)) {
        return false;
    }

    *notify_service_uuid = *service_uuid;
    *notify_characteristic_uuid = *characteristic_uuid;
    *notification_timeout_ms = kDefaultNotificationTimeoutMs;

    if (argc == 8) {
        return ParseInteger(argv[7], notification_timeout_ms);
    }

    if (argc >= 9) {
        *notify_service_uuid = argv[7];
        *notify_characteristic_uuid = argv[8];
    }

    if (argc == 10) {
        return ParseInteger(argv[9], notification_timeout_ms);
    }

    return true;
}

bool ParseConfigureWifiArguments(int argc, char** argv, std::string* ssid, std::string* password, int* timeout_ms) {
    if ((argc != 6 && argc != 7) || ssid == nullptr || password == nullptr || timeout_ms == nullptr) {
        return false;
    }

    *ssid = argv[4];
    *password = argv[5];
    *timeout_ms = 0;

    if (argc == 7) {
        return ParseNonNegativeInteger(argv[6], timeout_ms);
    }

    return true;
}

bool ParseConfigureWifiStartArguments(int argc, char** argv, std::string* ssid, std::string* password) {
    if (argc != 6 || ssid == nullptr || password == nullptr) {
        return false;
    }

    *ssid = argv[4];
    *password = argv[5];
    return true;
}

bool ParseCheckWifiResultArguments(int argc) {
    return argc == 4;
}

bool ParseRequestIpArguments(int argc, char** argv, int* timeout_ms) {
    if ((argc != 4 && argc != 5) || timeout_ms == nullptr) {
        return false;
    }

    *timeout_ms = 0;
    if (argc == 5) {
        return ParseNonNegativeInteger(argv[4], timeout_ms);
    }

    return true;
}

bool ParseWifiScanArguments(int argc, char** argv, std::string* ssid_prefix, int* timeout_ms) {
    if ((argc != 4 && argc != 5 && argc != 6) || ssid_prefix == nullptr || timeout_ms == nullptr) {
        return false;
    }

    ssid_prefix->clear();
    *timeout_ms = kDefaultWifiScanTimeoutMs;
    if (argc >= 5) {
        *ssid_prefix = argv[4];
    }
    if (argc == 6) {
        return ParseNonNegativeInteger(argv[5], timeout_ms);
    }

    return true;
}

bool ParseStressArguments(int argc, char** argv, int* rounds, int* delay_ms) {
    if ((argc != 5 && argc != 6) || rounds == nullptr || delay_ms == nullptr) {
        return false;
    }

    if (!ParseInteger(argv[4], rounds)) {
        return false;
    }

    *delay_ms = 0;
    if (argc == 6) {
        return ParseNonNegativeInteger(argv[5], delay_ms);
    }

    return true;
}

bool ParseStressConfigureWifiArguments(int argc, char** argv, std::string* ssid, std::string* password,
                                       int* rounds, int* timeout_ms, int* delay_ms) {
    if ((argc != 7 && argc != 8 && argc != 9) || ssid == nullptr || password == nullptr || rounds == nullptr ||
        timeout_ms == nullptr || delay_ms == nullptr) {
        return false;
    }

    *ssid = argv[4];
    *password = argv[5];
    if (!ParseInteger(argv[6], rounds)) {
        return false;
    }

    *timeout_ms = 0;
    *delay_ms = 0;
    if (argc >= 8 && !ParseNonNegativeInteger(argv[7], timeout_ms)) {
        return false;
    }
    if (argc == 9 && !ParseNonNegativeInteger(argv[8], delay_ms)) {
        return false;
    }

    return true;
}

bool ParseStressScanWifiArguments(int argc, char** argv, int* rounds, int* timeout_ms, int* delay_ms) {
    if ((argc != 5 && argc != 6 && argc != 7) || rounds == nullptr || timeout_ms == nullptr || delay_ms == nullptr) {
        return false;
    }

    if (!ParseInteger(argv[4], rounds)) {
        return false;
    }

    *timeout_ms = 0;
    *delay_ms = 0;
    if (argc >= 6 && !ParseNonNegativeInteger(argv[5], timeout_ms)) {
        return false;
    }
    if (argc == 7 && !ParseNonNegativeInteger(argv[6], delay_ms)) {
        return false;
    }

    return true;
}

std::string NormalizeAddressText(const std::string& value) {
    std::string normalized;
    normalized.reserve(value.size());

    for (unsigned char ch : value) {
        if (std::isxdigit(ch)) {
            normalized.push_back(static_cast<char>(std::toupper(ch)));
        }
    }

    return normalized;
}

bool ScanForDeviceAddress(OmniBleHandle handle, int scan_timeout_ms, const std::string& target_address,
                          OmniBleDeviceInfo* out_device, size_t* out_scan_count) {
    if (out_device != nullptr) {
        std::memset(out_device, 0, sizeof(*out_device));
    }

    size_t count = 0;
    OmniBleStatus status = omnible_scan_devices(handle, scan_timeout_ms, nullptr, &count);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Scan failed: " << ReadLastError(handle) << "\n";
        return false;
    }

    std::vector<OmniBleDeviceInfo> devices(count);
    for (;;) {
        size_t capacity = devices.size();
        status = omnible_scan_devices(handle, scan_timeout_ms, devices.data(), &capacity);
        if (status == OMNIBLE_STATUS_OK) {
            devices.resize(capacity);
            break;
        }

        if (status != OMNIBLE_STATUS_BUFFER_TOO_SMALL) {
            std::cerr << "Scan failed: " << ReadLastError(handle) << "\n";
            return false;
        }

        devices.resize(capacity);
    }

    if (out_scan_count != nullptr) {
        *out_scan_count = devices.size();
    }

    const std::string normalized_target = NormalizeAddressText(target_address);
    for (const auto& device : devices) {
        if (NormalizeAddressText(device.device_address) == normalized_target) {
            if (out_device != nullptr) {
                *out_device = device;
            }
            return true;
        }
    }

    std::cerr << "Scan did not find target device address: " << target_address << "\n";
    return false;
}

bool PrintScanResults(OmniBleHandle handle, int timeout_ms) {
    size_t count = 0;
    OmniBleStatus status = omnible_scan_devices(handle, timeout_ms, nullptr, &count);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Scan failed: " << ReadLastError(handle) << "\n";
        return false;
    }

    if (count == 0) {
        std::cout << "No BLE devices were found.\n";
        return true;
    }

    std::vector<OmniBleDeviceInfo> devices(count);
    for (;;) {
        size_t capacity = devices.size();
        status = omnible_scan_devices(handle, timeout_ms, devices.data(), &capacity);
        if (status == OMNIBLE_STATUS_OK) {
            devices.resize(capacity);
            break;
        }

        if (status != OMNIBLE_STATUS_BUFFER_TOO_SMALL) {
            std::cerr << "Scan failed: " << ReadLastError(handle) << "\n";
            return false;
        }

        devices.resize(capacity);
    }

    std::cout << "Discovered devices:\n";
    for (size_t index = 0; index < devices.size(); ++index) {
        const auto& device = devices[index];
        std::cout << "  [" << index << "] "
                  << "name=" << (device.device_name[0] != '\0' ? device.device_name : "(empty)")
                  << ", address=" << (device.device_address[0] != '\0' ? device.device_address : "(empty)")
                  << ", rssi=" << device.rssi
                  << ", connectable=" << CapabilityText(device.is_connectable) << "\n";
    }

    return true;
}

bool ReadAndPrintCharacteristic(OmniBleHandle handle, const std::string& service_uuid,
                                const std::string& characteristic_uuid, const char* operation_name) {
    uint8_t* read_data = nullptr;
    size_t read_size = 0;
    const OmniBleStatus status =
        omnible_read(handle, service_uuid.c_str(), characteristic_uuid.c_str(), &read_data, &read_size);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << operation_name << " failed: " << ReadLastError(handle) << "\n";
        return false;
    }

    std::cout << operation_name << ' ' << read_size << " bytes from " << service_uuid << " / "
              << characteristic_uuid << ":\n";
    PrintHex(read_data, read_size);
    omnible_free_memory(read_data);
    return true;
}

bool PollReadAndPrintCharacteristic(OmniBleHandle handle, const std::string& service_uuid,
                                    const std::string& characteristic_uuid, int timeout_ms,
                                    const char* operation_name) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    OmniBleStatus last_status = OMNIBLE_STATUS_OPERATION_FAILED;
    std::string last_error;
    bool saw_empty_read = false;

    while (true) {
        uint8_t* read_data = nullptr;
        size_t read_size = 0;
        last_status = omnible_read(handle, service_uuid.c_str(), characteristic_uuid.c_str(), &read_data, &read_size);
        if (last_status == OMNIBLE_STATUS_OK) {
            if (read_size > 0) {
                std::cout << operation_name << ' ' << read_size << " bytes from " << service_uuid << " / "
                          << characteristic_uuid << ":\n";
                PrintHex(read_data, read_size);
                omnible_free_memory(read_data);
                return true;
            }

            omnible_free_memory(read_data);
            saw_empty_read = true;
            last_error.clear();
        } else {
            last_error = ReadLastError(handle);
            if (last_status == OMNIBLE_STATUS_INVALID_ARGUMENT || last_status == OMNIBLE_STATUS_NOT_CONNECTED ||
                last_status == OMNIBLE_STATUS_DEVICE_NOT_FOUND) {
                break;
            }
        }

        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            break;
        }

        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
        const auto sleep_duration = std::min(std::chrono::milliseconds(kReadPollIntervalMs), remaining);
        if (sleep_duration.count() > 0) {
            std::this_thread::sleep_for(sleep_duration);
        }
    }

    if (last_status == OMNIBLE_STATUS_INVALID_ARGUMENT || last_status == OMNIBLE_STATUS_NOT_CONNECTED ||
        last_status == OMNIBLE_STATUS_DEVICE_NOT_FOUND) {
        std::cerr << operation_name << " failed: " << last_error << "\n";
    } else if (saw_empty_read && last_error.empty()) {
        std::cerr << operation_name << " failed: timed out after " << timeout_ms
                  << " ms after only receiving empty reads.\n";
    } else if (last_error.empty()) {
        std::cerr << operation_name << " failed: timed out after " << timeout_ms << " ms.\n";
    } else {
        std::cerr << operation_name << " failed: timed out after " << timeout_ms
                  << " ms. Last error: " << last_error << "\n";
    }
    return false;
}

bool IsUnexpectedTimeWinRtError(const std::string& error_text) {
    return error_text.find("WinRT Exception. Error code -2147483634") != std::string::npos;
}

bool WriteAndPrintNotification(OmniBleHandle handle, bool use_write_request, const std::string& write_service_uuid,
                               const std::string& write_characteristic_uuid, const std::vector<uint8_t>& payload,
                               const std::string& notify_service_uuid,
                               const std::string& notify_characteristic_uuid, int notification_timeout_ms) {
    uint8_t* notify_data = nullptr;
    size_t notify_size = 0;
    const OmniBleStatus status = use_write_request
                                       ? omnible_write_request_and_wait_for_notification(
                                             handle, write_service_uuid.c_str(), write_characteristic_uuid.c_str(),
                                             payload.data(), payload.size(), notify_service_uuid.c_str(),
                                             notify_characteristic_uuid.c_str(), notification_timeout_ms, &notify_data,
                                             &notify_size)
                                       : omnible_write_command_and_wait_for_notification(
                                             handle, write_service_uuid.c_str(), write_characteristic_uuid.c_str(),
                                             payload.data(), payload.size(), notify_service_uuid.c_str(),
                                             notify_characteristic_uuid.c_str(), notification_timeout_ms, &notify_data,
                                             &notify_size);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << (use_write_request ? "Write request + notify failed: " : "Write command + notify failed: ")
                  << ReadLastError(handle) << "\n";
        return false;
    }

    std::cout << (use_write_request ? "Write request" : "Write command") << " succeeded for " << write_service_uuid
              << " / " << write_characteristic_uuid << ".\n";
    std::cout << "Received " << notify_size << " bytes from notification/indication " << notify_service_uuid
              << " / " << notify_characteristic_uuid << ":\n";
    PrintHex(notify_data, notify_size);
    omnible_free_memory(notify_data);
    return true;
}

bool WaitAndPrintNotification(OmniBleHandle handle, const std::string& notify_service_uuid,
                              const std::string& notify_characteristic_uuid, int notification_timeout_ms) {
    uint8_t* notify_data = nullptr;
    size_t notify_size = 0;
    const OmniBleStatus status = omnible_wait_for_notification(handle, notify_service_uuid.c_str(),
                                                                 notify_characteristic_uuid.c_str(),
                                                                 notification_timeout_ms, &notify_data, &notify_size);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Wait for notification failed: " << ReadLastError(handle) << "\n";
        return false;
    }

    std::cout << "Received " << notify_size << " bytes from notification/indication " << notify_service_uuid
              << " / " << notify_characteristic_uuid << ":\n";
    PrintHex(notify_data, notify_size);
    omnible_free_memory(notify_data);
    return true;
}

enum class WifiConfigState {
    Pending,
    Success,
    Failure,
};

void CopyTextToResponseBuffer(const std::string& text, char* buffer, size_t buffer_size) {
    if (buffer == nullptr || buffer_size == 0) {
        return;
    }

    std::memset(buffer, 0, buffer_size);
    const size_t copy_size = std::min(text.size(), buffer_size - 1);
    if (copy_size > 0) {
        std::memcpy(buffer, text.data(), copy_size);
    }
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

bool BuildWifiConfigRequest(const std::string& ssid, const std::string& password, std::vector<uint8_t>* request,
                            std::string* error_message) {
    if (request == nullptr) {
        return false;
    }

    if (ssid.empty()) {
        if (error_message != nullptr) {
            *error_message = "Wi-Fi SSID must not be empty.";
        }
        return false;
    }
    if (ssid.size() > OMNIBLE_WIFI_SSID_FIELD_LENGTH) {
        if (error_message != nullptr) {
            *error_message = "Wi-Fi SSID exceeds the 32-byte protocol field length.";
        }
        return false;
    }
    if (password.size() > OMNIBLE_WIFI_PASSWORD_FIELD_LENGTH) {
        if (error_message != nullptr) {
            *error_message = "Wi-Fi password exceeds the 32-byte protocol field length.";
        }
        return false;
    }

    request->assign(kWifiConfigRequestLength, 0);
    std::memcpy(request->data(), kWifiConfigCommandId, kProtocolCommandIdLength);
    if (!CopyTextToProtocolField(ssid, request->data() + kProtocolCommandIdLength, OMNIBLE_WIFI_SSID_FIELD_LENGTH) ||
        !CopyTextToProtocolField(password,
                                 request->data() + kProtocolCommandIdLength + OMNIBLE_WIFI_SSID_FIELD_LENGTH,
                                 OMNIBLE_WIFI_PASSWORD_FIELD_LENGTH)) {
        if (error_message != nullptr) {
            *error_message = "Failed to encode the Wi-Fi provisioning request payload.";
        }
        return false;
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
    CopyTextToResponseBuffer(
        ParseProtocolTextField(raw_response + kProtocolCommandIdLength + 1, OMNIBLE_WIFI_REASON_FIELD_LENGTH),
        response->reason, sizeof(response->reason));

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

bool ConfigureWifiStart(OmniBleHandle handle, const std::string& ssid, const std::string& password) {
    std::vector<uint8_t> request;
    std::string error_message;
    if (!BuildWifiConfigRequest(ssid, password, &request, &error_message)) {
        std::cerr << "Configure Wi-Fi start failed: " << error_message << "\n";
        return false;
    }

    OmniBleStatus status =
        omnible_write_request(handle, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid, request.data(),
                               request.size());
    if (status != OMNIBLE_STATUS_OK) {
        const std::string write_request_error = ReadLastError(handle);
        if (IsWindowsGattAccessDeniedFallbackError(write_request_error)) {
            std::cout << "Write request hit the Windows GATT AccessDenied fallback path. Retrying as write command.\n";
            status = omnible_write_command(handle, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid,
                                            request.data(), request.size());
            if (status != OMNIBLE_STATUS_OK) {
                std::cerr << "Configure Wi-Fi start failed: write-request error=" << write_request_error
                          << "; write-command retry error=" << ReadLastError(handle) << "\n";
                return false;
            }
        } else {
            std::cerr << "Configure Wi-Fi start failed: " << write_request_error << "\n";
            return false;
        }
    }

    std::cout << "Wi-Fi provisioning start request sent to " << kFixedProtocolServiceUuid << " / "
              << kFixedProtocolCharacteristicUuid << ". The device should update status asynchronously.\n";
    return true;
}

bool CheckWifiResultAndPrintResponse(OmniBleHandle handle) {
    uint8_t* raw_response = nullptr;
    size_t raw_response_size = 0;
    const OmniBleStatus status = omnible_read(handle, kFixedProtocolServiceUuid,
                                                  kFixedProtocolCharacteristicUuid, &raw_response,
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
    const OmniBleStatus status = omnible_configure_wifi(handle, ssid.c_str(), password.c_str(), timeout_ms,
                                                           &response);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Configure Wi-Fi transport/protocol failed: " << ReadLastError(handle) << "\n";
        return false;
    }

    if (response.result == 0) {
        std::cout << "Wi-Fi provisioning response received. transport=OK, device_result=success"
                  << ", reason=" << response.reason << "\n";
        std::cout << "If the device exits BLE provisioning mode after this step, it may stop advertising and may not"
                     " show up in a later scan. If you still need the IP, keep this BLE connection open and request"
                     " it before disconnecting.\n";
        return true;
    }

    std::cerr << "Wi-Fi provisioning response received. transport=OK, device_result=failure"
              << ", reason=" << response.reason << "\n";
    return false;
}

bool ConfigureWifiAndWaitForNotificationResponse(OmniBleHandle handle, const std::string& ssid,
                                                 const std::string& password, int timeout_ms) {
    std::vector<uint8_t> request;
    std::string error_message;
    if (!BuildWifiConfigRequest(ssid, password, &request, &error_message)) {
        std::cerr << "Configure Wi-Fi notify failed: " << error_message << "\n";
        return false;
    }

    const int effective_timeout = timeout_ms > 0 ? timeout_ms : kDefaultWifiWorkflowTimeoutMs;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(effective_timeout);
    std::string last_status_signature;

    std::cout << "Sending non-blocking Wi-Fi provisioning request and waiting for status notifications for up to "
              << effective_timeout << " ms on " << kFixedProtocolServiceUuid << " / "
              << kFixedProtocolCharacteristicUuid << ".\n";

    OmniBleStatus status =
        omnible_write_request(handle, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid, request.data(),
                               request.size());
    if (status != OMNIBLE_STATUS_OK) {
        const std::string write_request_error = ReadLastError(handle);
        if (IsWindowsGattAccessDeniedFallbackError(write_request_error)) {
            std::cout << "Write request hit the Windows GATT AccessDenied fallback path. Retrying as write command.\n";
            status = omnible_write_command(handle, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid,
                                            request.data(), request.size());
            if (status != OMNIBLE_STATUS_OK) {
                std::cerr << "Configure Wi-Fi notify failed: write-request error=" << write_request_error
                          << "; write-command retry error=" << ReadLastError(handle) << "\n";
                return false;
            }
        } else {
            std::cerr << "Configure Wi-Fi notify failed: " << write_request_error << "\n";
            return false;
        }
    }

    while (true) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            break;
        }

        const int remaining_timeout_ms =
            static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());

        uint8_t* notify_data = nullptr;
        size_t notify_size = 0;
        status = omnible_wait_for_notification(handle, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid,
                                               remaining_timeout_ms, &notify_data, &notify_size);

        if (status != OMNIBLE_STATUS_OK) {
            std::cerr << "Configure Wi-Fi notify failed: " << ReadLastError(handle) << "\n";
            return false;
        }

        std::cout << "Received " << notify_size << " bytes from notification/indication "
                  << kFixedProtocolServiceUuid << " / " << kFixedProtocolCharacteristicUuid << ":\n";
        PrintHex(notify_data, notify_size);

        OmniBleWifiConfigResponse response{};
        WifiConfigState state = WifiConfigState::Failure;
        error_message.clear();
        const bool parsed =
            ParseWifiConfigStatusPayload(notify_data, notify_size, &response, &state, &error_message);
        omnible_free_memory(notify_data);
        if (!parsed) {
            std::cerr << "Configure Wi-Fi notify failed: " << error_message << "\n";
            return false;
        }

        const std::string signature =
            std::to_string(static_cast<int>(response.result)) + "|" + std::string(response.reason);
        if (signature != last_status_signature) {
            PrintWifiConfigStatus(response, state);
            last_status_signature = signature;
        }

        if (state == WifiConfigState::Success) {
            std::cout << "If the device exits BLE provisioning mode after this step, it may stop advertising and may"
                         " not show up in a later scan. If you still need the IP, keep this BLE connection open and"
                         " request it before disconnecting.\n";
            return true;
        }
        if (state == WifiConfigState::Failure) {
            return false;
        }
    }

    std::cerr << "Configure Wi-Fi notify failed: timed out while waiting for a final Wi-Fi status notification.\n";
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

bool ScanWifiAndPrintResults(OmniBleHandle handle, const std::string& ssid_prefix, int timeout_ms) {
    OmniBleWifiScanResult* results = nullptr;
    size_t result_count = 0;
    uint8_t device_status_code = 0;
    const OmniBleStatus status = omnible_scan_wifi(
        handle, ssid_prefix.empty() ? nullptr : ssid_prefix.c_str(), OMNIBLE_A003_DEFAULT_SCAN_TIME_SECONDS,
        OMNIBLE_A003_FRAGMENT_SIZE, timeout_ms, &results, &result_count, &device_status_code);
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

bool ScanWifiOnce(OmniBleHandle handle, int timeout_ms, const std::string& log_prefix, size_t* out_ssid_count) {
    OmniBleWifiScanResult* results = nullptr;
    size_t result_count = 0;
    uint8_t device_status_code = 0;
    const OmniBleStatus status = omnible_scan_wifi(
        handle, nullptr, OMNIBLE_A003_DEFAULT_SCAN_TIME_SECONDS, OMNIBLE_A003_FRAGMENT_SIZE, timeout_ms,
        &results, &result_count, &device_status_code);
    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << log_prefix << " Wi-Fi scan failed: " << ReadLastError(handle);
        if (status == OMNIBLE_STATUS_REMOTE_ERROR) {
            std::cerr << " (device status=" << static_cast<unsigned int>(device_status_code) << ')';
        }
        std::cerr << "\n";
        return false;
    }

    if (out_ssid_count != nullptr) {
        *out_ssid_count = result_count;
    }
    std::cout << log_prefix << " Wi-Fi list (" << result_count << "):\n";
    for (size_t index = 0; index < result_count; ++index) {
        std::cout << log_prefix << "   [" << index << "] " << results[index].ssid << "\n";
    }
    omnible_free_memory(results);
    return true;
}

bool ConfigureWifiAndWaitForIp(OmniBleHandle handle, const std::string& ssid, const std::string& password,
                               int timeout_ms) {
    if (!ConfigureWifiAndPrintResponse(handle, ssid, password, timeout_ms)) {
        return false;
    }

    const int effective_timeout = timeout_ms > 0 ? timeout_ms : kDefaultWifiWorkflowTimeoutMs;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(effective_timeout);
    std::cout << "Polling the current BLE connection for an IP for up to " << effective_timeout << " ms.\n";

    while (true) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            break;
        }

        const int remaining_timeout_ms =
            static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
        const int request_timeout_ms = std::min(remaining_timeout_ms, kDefaultReadPollTimeoutMs);

        OmniBleIpResponse response{};
        const OmniBleStatus status = omnible_request_ip(handle, request_timeout_ms, &response);
        if (status != OMNIBLE_STATUS_OK) {
            std::cerr << "Request IP failed: " << ReadLastError(handle) << "\n";
            return false;
        }

        if (response.result == OMNIBLE_IP_RESULT_SUCCESS) {
            if (response.ip[0] != '\0') {
                std::cout << "IP response received. transport=OK, device_result=success"
                          << ", ip=" << response.ip << "\n";
                return true;
            }

            std::cout << "IP response received, but the IP field is still empty. Retrying while the current BLE"
                         " connection is open.\n";
        } else if (response.result == OMNIBLE_IP_RESULT_CONFIGURING) {
            std::cout << "IP response received. transport=OK, device_result=configuring"
                      << ", reason=" << response.reason << "\n";
        } else if (response.result == OMNIBLE_IP_RESULT_NOT_CONFIGURED) {
            std::cerr << "IP response received. transport=OK, device_result=not_configured"
                      << ", reason=" << response.reason << "\n";
            return false;
        } else if (response.result == OMNIBLE_IP_RESULT_CONFIGURE_FAILED) {
            std::cerr << "IP response received. transport=OK, device_result=configure_failed"
                      << ", reason=" << response.reason << "\n";
            return false;
        } else {
            std::cerr << "IP response received. transport=OK, device_result=unknown"
                      << ", reason=" << response.reason << "\n";
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(kReadPollIntervalMs));
    }

    std::cerr << "Request IP timed out while waiting for a non-empty IP on the current BLE connection.\n";
    return false;
}

bool RunFixedDeviceStressTest(OmniBleHandle handle, const std::string& device_address, int rounds, int delay_ms) {
    size_t success_rounds = 0;
    size_t failure_rounds = 0;
    long long total_round_ms = 0;
    long long fastest_round_ms = -1;
    long long slowest_round_ms = 0;

    std::cout << "Starting fixed-device stress test: address=" << device_address << ", rounds=" << rounds
              << ", delay_ms=" << delay_ms << "\n";

    for (int round = 1; round <= rounds; ++round) {
        const auto round_start = std::chrono::steady_clock::now();
        bool round_ok = true;

        const auto connect_start = std::chrono::steady_clock::now();
        OmniBleStatus status = omnible_connect_by_address(handle, device_address.c_str(), kDefaultConnectTimeoutMs);
        const auto connect_ms =
            static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now() - connect_start)
                                       .count());
        if (status != OMNIBLE_STATUS_OK) {
            round_ok = false;
            std::cerr << "[round " << round << "] connect failed after " << connect_ms
                      << " ms: " << ReadLastError(handle) << "\n";
        } else {
            std::cout << "[round " << round << "] connect ok in " << connect_ms << " ms\n";

            uint16_t mtu = 0;
            const auto mtu_start = std::chrono::steady_clock::now();
            status = omnible_get_mtu(handle, &mtu);
            const auto mtu_ms =
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                           std::chrono::steady_clock::now() - mtu_start)
                                           .count());
            if (status != OMNIBLE_STATUS_OK) {
                round_ok = false;
                std::cerr << "[round " << round << "] get mtu failed after " << mtu_ms
                          << " ms: " << ReadLastError(handle) << "\n";
            } else {
                size_t characteristic_count = 0;
                const auto list_start = std::chrono::steady_clock::now();
                status = omnible_list_characteristics(handle, nullptr, &characteristic_count);
                const auto list_ms =
                    static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                               std::chrono::steady_clock::now() - list_start)
                                               .count());
                if (status != OMNIBLE_STATUS_OK) {
                    round_ok = false;
                    std::cerr << "[round " << round << "] list characteristics failed after " << list_ms
                              << " ms: " << ReadLastError(handle) << "\n";
                } else {
                    std::cout << "[round " << round << "] mtu=" << mtu << ", characteristics="
                              << characteristic_count << ", get_mtu_ms=" << mtu_ms
                              << ", list_ms=" << list_ms << "\n";
                }
            }
        }

        const auto disconnect_start = std::chrono::steady_clock::now();
        const OmniBleStatus disconnect_status = omnible_disconnect(handle);
        const auto disconnect_ms =
            static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now() - disconnect_start)
                                       .count());
        if (disconnect_status != OMNIBLE_STATUS_OK) {
            round_ok = false;
            std::cerr << "[round " << round << "] disconnect failed after " << disconnect_ms
                      << " ms: " << ReadLastError(handle) << "\n";
        }

        const auto round_ms = static_cast<long long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - round_start)
                .count());
        if (round_ok) {
            ++success_rounds;
            total_round_ms += round_ms;
            if (fastest_round_ms < 0 || round_ms < fastest_round_ms) {
                fastest_round_ms = round_ms;
            }
            if (round_ms > slowest_round_ms) {
                slowest_round_ms = round_ms;
            }
        } else {
            ++failure_rounds;
        }

        std::cout << "[round " << round << "] total_ms=" << round_ms
                  << ", status=" << (round_ok ? "ok" : "fail") << "\n";

        if (delay_ms > 0 && round < rounds) {
            std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        }
    }

    std::cout << "Stress summary: rounds=" << rounds << ", success=" << success_rounds
              << ", failure=" << failure_rounds;
    if (success_rounds > 0) {
        std::cout << ", avg_ms=" << (total_round_ms / static_cast<long long>(success_rounds))
                  << ", fastest_ms=" << fastest_round_ms << ", slowest_ms=" << slowest_round_ms;
    }
    std::cout << "\n";

    return failure_rounds == 0;
}

bool RunConfigureWifiStressTest(OmniBleHandle handle, const std::string& device_address,
                                const std::string& ssid, const std::string& password, int rounds, int timeout_ms,
                                int delay_ms) {
    size_t success_rounds = 0;
    size_t failure_rounds = 0;
    long long total_round_ms = 0;
    long long fastest_round_ms = -1;
    long long slowest_round_ms = 0;

    std::cout << "Starting Wi-Fi provisioning workflow stress test: address=" << device_address
              << ", ssid=" << ssid << ", rounds=" << rounds << ", scan_timeout_ms=" << kDefaultScanTimeoutMs
              << ", connect_timeout_ms=" << kDefaultConnectTimeoutMs << ", wifi_timeout_ms=" << timeout_ms
              << ", delay_ms=" << delay_ms << "\n";

    for (int round = 1; round <= rounds; ++round) {
        const auto round_start = std::chrono::steady_clock::now();
        bool round_ok = false;
        OmniBleDeviceInfo matched_device{};
        size_t scan_count = 0;

        const auto scan_start = std::chrono::steady_clock::now();
        if (!ScanForDeviceAddress(handle, kDefaultScanTimeoutMs, device_address, &matched_device, &scan_count)) {
            const auto scan_ms = static_cast<long long>(
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - scan_start)
                    .count());
            std::cerr << "[round " << round << "] scan failed after " << scan_ms << " ms\n";
        } else {
            const auto scan_ms = static_cast<long long>(
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - scan_start)
                    .count());
            std::cout << "[round " << round << "] scan ok in " << scan_ms << " ms, devices=" << scan_count
                      << ", target=" << matched_device.device_address << "\n";

            const auto connect_start = std::chrono::steady_clock::now();
            const OmniBleStatus connect_status =
                omnible_connect_by_address(handle, device_address.c_str(), kDefaultConnectTimeoutMs);
            const auto connect_ms = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                               std::chrono::steady_clock::now() - connect_start)
                                                               .count());
            if (connect_status != OMNIBLE_STATUS_OK) {
                std::cerr << "[round " << round << "] connect failed after " << connect_ms
                          << " ms: " << ReadLastError(handle) << "\n";
            } else {
                std::cout << "[round " << round << "] connect ok in " << connect_ms << " ms\n";

                const auto wifi_start = std::chrono::steady_clock::now();
                round_ok = ConfigureWifiAndWaitForIp(handle, ssid, password, timeout_ms);
                const auto wifi_ms = static_cast<long long>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                                          wifi_start)
                        .count());
                std::cout << "[round " << round << "] wifi_flow_ms=" << wifi_ms
                          << ", status=" << (round_ok ? "ok" : "fail") << "\n";
            }
        }

        const auto disconnect_start = std::chrono::steady_clock::now();
        const OmniBleStatus disconnect_status = omnible_disconnect(handle);
        const auto disconnect_ms =
            static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now() - disconnect_start)
                                       .count());
        if (disconnect_status != OMNIBLE_STATUS_OK) {
            round_ok = false;
            std::cerr << "[round " << round << "] disconnect failed after " << disconnect_ms
                      << " ms: " << ReadLastError(handle) << "\n";
        }

        const auto round_ms = static_cast<long long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - round_start)
                .count());
        if (round_ok) {
            ++success_rounds;
            total_round_ms += round_ms;
            if (fastest_round_ms < 0 || round_ms < fastest_round_ms) {
                fastest_round_ms = round_ms;
            }
            if (round_ms > slowest_round_ms) {
                slowest_round_ms = round_ms;
            }
        } else {
            ++failure_rounds;
        }

        std::cout << "[round " << round << "] total_ms=" << round_ms
                  << ", status=" << (round_ok ? "ok" : "fail") << "\n";

        if (delay_ms > 0 && round < rounds) {
            std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        }
    }

    std::cout << "Stress summary: rounds=" << rounds << ", success=" << success_rounds
              << ", failure=" << failure_rounds;
    if (success_rounds > 0) {
        std::cout << ", avg_ms=" << (total_round_ms / static_cast<long long>(success_rounds))
                  << ", fastest_ms=" << fastest_round_ms << ", slowest_ms=" << slowest_round_ms;
    }
    std::cout << "\n";

    return failure_rounds == 0;
}

bool RunScanWifiStressTest(OmniBleHandle handle, const std::string& device_address, int rounds, int timeout_ms,
                           int delay_ms) {
    size_t success_rounds = 0;
    size_t failure_rounds = 0;
    long long total_round_ms = 0;
    long long fastest_round_ms = -1;
    long long slowest_round_ms = 0;

    std::cout << "Starting Wi-Fi scan stress test: address=" << device_address << ", rounds=" << rounds
              << ", scan_timeout_ms=" << kDefaultScanTimeoutMs << ", connect_timeout_ms=" << kDefaultConnectTimeoutMs
              << ", wifi_timeout_ms=" << timeout_ms << ", delay_ms=" << delay_ms << "\n";

    for (int round = 1; round <= rounds; ++round) {
        const auto round_start = std::chrono::steady_clock::now();
        bool round_ok = false;
        OmniBleDeviceInfo matched_device{};
        size_t scan_count = 0;

        const auto scan_start = std::chrono::steady_clock::now();
        if (!ScanForDeviceAddress(handle, kDefaultScanTimeoutMs, device_address, &matched_device, &scan_count)) {
            const auto scan_ms = static_cast<long long>(
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - scan_start)
                    .count());
            std::cerr << "[round " << round << "] scan failed after " << scan_ms << " ms\n";
        } else {
            const auto scan_ms = static_cast<long long>(
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - scan_start)
                    .count());
            std::cout << "[round " << round << "] scan ok in " << scan_ms << " ms, devices=" << scan_count
                      << ", target=" << matched_device.device_address << "\n";

            const auto connect_start = std::chrono::steady_clock::now();
            const OmniBleStatus connect_status =
                omnible_connect_by_address(handle, device_address.c_str(), kDefaultConnectTimeoutMs);
            const auto connect_ms = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                               std::chrono::steady_clock::now() - connect_start)
                                                               .count());
            if (connect_status != OMNIBLE_STATUS_OK) {
                std::cerr << "[round " << round << "] connect failed after " << connect_ms
                          << " ms: " << ReadLastError(handle) << "\n";
            } else {
                std::cout << "[round " << round << "] connect ok in " << connect_ms << " ms\n";

                size_t ssid_count = 0;
                const auto wifi_start = std::chrono::steady_clock::now();
                round_ok = ScanWifiOnce(handle, timeout_ms, "[round " + std::to_string(round) + "]", &ssid_count);
                const auto wifi_ms = static_cast<long long>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                                          wifi_start)
                        .count());
                std::cout << "[round " << round << "] wifi_scan_ms=" << wifi_ms << ", ssid_count=" << ssid_count
                          << ", status=" << (round_ok ? "ok" : "fail") << "\n";
            }
        }

        const auto disconnect_start = std::chrono::steady_clock::now();
        const OmniBleStatus disconnect_status = omnible_disconnect(handle);
        const auto disconnect_ms =
            static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now() - disconnect_start)
                                       .count());
        if (disconnect_status != OMNIBLE_STATUS_OK) {
            round_ok = false;
            std::cerr << "[round " << round << "] disconnect failed after " << disconnect_ms
                      << " ms: " << ReadLastError(handle) << "\n";
        }

        const auto round_ms = static_cast<long long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - round_start)
                .count());
        if (round_ok) {
            ++success_rounds;
            total_round_ms += round_ms;
            if (fastest_round_ms < 0 || round_ms < fastest_round_ms) {
                fastest_round_ms = round_ms;
            }
            if (round_ms > slowest_round_ms) {
                slowest_round_ms = round_ms;
            }
        } else {
            ++failure_rounds;
        }

        std::cout << "[round " << round << "] total_ms=" << round_ms
                  << ", status=" << (round_ok ? "ok" : "fail") << "\n";

        if (delay_ms > 0 && round < rounds) {
            std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        }
    }

    std::cout << "Stress summary: rounds=" << rounds << ", success=" << success_rounds
              << ", failure=" << failure_rounds;
    if (success_rounds > 0) {
        std::cout << ", avg_ms=" << (total_round_ms / static_cast<long long>(success_rounds))
                  << ", fastest_ms=" << fastest_round_ms << ", slowest_ms=" << slowest_round_ms;
    }
    std::cout << "\n";

    return failure_rounds == 0;
}


// ===== Parallel scan infrastructure =====

struct ParallelScanEntry {
    std::string name;
    std::string address;
    int16_t rssi = 0;
    bool connectable = false;
    std::chrono::steady_clock::time_point last_seen;
};

class ParallelDeviceTable {
public:
    void Upsert(const OmniBleDeviceInfo& info) {
        const std::string key = NormalizeAddressText(info.device_address);
        if (key.empty()) {
            return;
        }
        std::lock_guard<std::mutex> guard(mutex_);
        auto& entry = devices_[key];
        entry.name = (info.device_name[0] != '\0') ? info.device_name : std::string("(empty)");
        entry.address = info.device_address;
        entry.rssi = info.rssi;
        entry.connectable = info.is_connectable != 0;
        entry.last_seen = std::chrono::steady_clock::now();
    }

    void Prune(std::chrono::seconds ttl) {
        const auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> guard(mutex_);
        for (auto it = devices_.begin(); it != devices_.end();) {
            if (now - it->second.last_seen > ttl) {
                it = devices_.erase(it);
            } else {
                ++it;
            }
        }
    }

    std::vector<ParallelScanEntry> Snapshot() const {
        std::lock_guard<std::mutex> guard(mutex_);
        std::vector<ParallelScanEntry> result;
        result.reserve(devices_.size());
        for (std::map<std::string, ParallelScanEntry>::const_iterator it = devices_.begin();
             it != devices_.end(); ++it) {
            result.push_back(it->second);
        }
        return result;
    }

private:
    mutable std::mutex mutex_;
    std::map<std::string, ParallelScanEntry> devices_;
};

void ParallelScanCallback(const OmniBleDeviceInfo* device, OmniBleScanEventType /*event_type*/,
                          void* user_data) {
    if (device == nullptr || user_data == nullptr) {
        return;
    }
    static_cast<ParallelDeviceTable*>(user_data)->Upsert(*device);
}

void PrintParallelDeviceTable(const std::vector<ParallelScanEntry>& devices) {
    std::cout << "Discovered devices (" << devices.size() << "):\n";
    for (size_t i = 0; i < devices.size(); ++i) {
        const auto& d = devices[i];
        std::cout << "  [" << i << "] name=" << d.name << ", address=" << d.address
                  << ", rssi=" << d.rssi << ", connectable=" << CapabilityText(d.connectable ? 1 : 0) << "\n";
    }
}

void ScanLoop(OmniBleHandle scan_handle, ParallelDeviceTable& table, std::atomic<bool>& running,
              std::atomic<bool>& paused, int scan_timeout_ms) {
    const int effective_timeout = scan_timeout_ms > 0 ? scan_timeout_ms : kDefaultScanTimeoutMs;
    while (running.load()) {
        if (paused.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }
        OmniBleDeviceInfo* out_items = nullptr;
        size_t out_count = 0;
        const OmniBleStatus status = omnible_scan_devices_realtime(
            scan_handle, effective_timeout, ParallelScanCallback, &table, &out_items, &out_count);
        if (out_items != nullptr) {
            omnible_free_memory(out_items);
        }
        if (status != OMNIBLE_STATUS_OK) {
            std::cerr << "[scan] realtime scan failed: " << ReadLastError(scan_handle) << "\n";
        }
        table.Prune(std::chrono::seconds(15));
    }
}

bool ReadParallelSelection(const std::string& prompt, int max_index, int* out_value) {
    std::cout << prompt << " (0-" << max_index << "): ";
    int value = 0;
    if (!(std::cin >> value)) {
        return false;
    }
    std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    if (value < 0 || value > max_index) {
        std::cout << "Invalid selection.\n";
        return false;
    }
    *out_value = value;
    return true;
}

int ReadParallelLineInt() {
    int value = 0;
    if (!(std::cin >> value)) {
        return -1;
    }
    std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    return value;
}

std::string ReadParallelLine() {
    std::string value;
    if (!std::getline(std::cin, value)) {
        return {};
    }
    return value;
}

int RunParallelMode(int scan_timeout_ms, int connect_timeout_ms) {
    OmniBleHandle scan_handle = nullptr;
    OmniBleHandle work_handle = nullptr;

    if (omnible_create(&scan_handle) != OMNIBLE_STATUS_OK) {
        std::cerr << "Failed to create scan session.\n";
        return 1;
    }
    if (omnible_create(&work_handle) != OMNIBLE_STATUS_OK) {
        std::cerr << "Failed to create work session.\n";
        omnible_destroy(scan_handle);
        return 1;
    }

    ParallelDeviceTable table;
    std::atomic<bool> running(true);
    std::atomic<bool> paused(false);
    std::thread scanner(ScanLoop, scan_handle, std::ref(table), std::ref(running), std::ref(paused),
                        scan_timeout_ms);

    bool connected = false;
    std::string connected_address;

    std::cout << "Parallel mode started. Background scan is running.\n";
    std::cout << "Connect timeout = " << connect_timeout_ms << " ms, scan timeout = " << scan_timeout_ms << " ms.\n";

    auto ensure_disconnected = [&]() {
        if (connected) {
            omnible_disconnect(work_handle);
            connected = false;
            connected_address.clear();
        }
    };

    int exit_code = 0;
    while (true) {
        std::cout << "\nParallel menu:\n"
                  << "  [0] Exit\n"
                  << "  [1] Refresh device list\n"
                  << "  [2] Connect by address\n"
                  << "  [3] Disconnect\n"
                  << "  [4] List characteristics\n"
                  << "  [5] Read characteristic\n"
                  << "  [6] Write request\n"
                  << "  [7] Configure Wi-Fi\n"
                  << "  [8] Request IP\n"
                  << "  [9] Scan Wi-Fi\n";
        if (connected) {
            std::cout << "  (connected to " << connected_address << ")\n";
        } else {
            std::cout << "  (not connected)\n";
        }

        int cmd = -1;
        if (!ReadParallelSelection("Select action", 9, &cmd)) {
            if (std::cin.eof()) {
                break;
            }
            continue;
        }

        if (cmd == 0) {
            break;
        } else if (cmd == 1) {
            PrintParallelDeviceTable(table.Snapshot());
        } else if (cmd == 2) {
            auto devices = table.Snapshot();
            if (devices.empty()) {
                std::cout << "No devices found yet. Wait for the scan and retry.\n";
                continue;
            }
            PrintParallelDeviceTable(devices);
            int idx = -1;
            if (!ReadParallelSelection("Select device index", static_cast<int>(devices.size() - 1), &idx)) {
                continue;
            }
            const std::string addr = devices[idx].address;
            std::cout << "Connecting to " << addr << " (scan paused during connect)...\n";
            paused.store(true);
            const OmniBleStatus status =
                omnible_connect_by_address(work_handle, addr.c_str(), connect_timeout_ms);
            paused.store(false);
            if (status != OMNIBLE_STATUS_OK) {
                std::cerr << "Connect failed: " << ReadLastError(work_handle) << "\n";
                continue;
            }
            connected = true;
            connected_address = addr;
            std::cout << "Connected to " << addr << ".\n";
            uint16_t mtu = 0;
            if (omnible_get_mtu(work_handle, &mtu) == OMNIBLE_STATUS_OK) {
                std::cout << "MTU = " << mtu << "\n";
            }
        } else if (cmd == 3) {
            ensure_disconnected();
            std::cout << "Disconnected.\n";
        } else if (cmd == 4) {
            if (!connected) {
                std::cout << "Not connected. Connect first.\n";
                continue;
            }
            PrintCharacteristics(work_handle);
        } else if (cmd == 5) {
            if (!connected) {
                std::cout << "Not connected. Connect first.\n";
                continue;
            }
            std::cout << "service_uuid: ";
            std::string svc = ReadParallelLine();
            std::cout << "characteristic_uuid: ";
            std::string chr = ReadParallelLine();
            if (svc.empty() || chr.empty()) {
                std::cout << "Invalid UUID.\n";
                continue;
            }
            ReadAndPrintCharacteristic(work_handle, svc, chr, "Read");
        } else if (cmd == 6) {
            if (!connected) {
                std::cout << "Not connected. Connect first.\n";
                continue;
            }
            std::cout << "service_uuid: ";
            std::string svc = ReadParallelLine();
            std::cout << "characteristic_uuid: ";
            std::string chr = ReadParallelLine();
            std::cout << "hex payload: ";
            std::string hex_text = ReadParallelLine();
            std::vector<uint8_t> payload;
            if (!ParseHexPayload(hex_text, &payload)) {
                std::cout << "Invalid hex payload.\n";
                continue;
            }
            const OmniBleStatus status =
                omnible_write_request(work_handle, svc.c_str(), chr.c_str(), payload.data(), payload.size());
            if (status != OMNIBLE_STATUS_OK) {
                std::cerr << "Write request failed: " << ReadLastError(work_handle) << "\n";
            } else {
                std::cout << "Write request succeeded for " << svc << " / " << chr << ".\n";
            }
        } else if (cmd == 7) {
            if (!connected) {
                std::cout << "Not connected. Connect first.\n";
                continue;
            }
            std::cout << "Wi-Fi SSID: ";
            std::string ssid = ReadParallelLine();
            std::cout << "Wi-Fi password (empty for open): ";
            std::string password = ReadParallelLine();
            ConfigureWifiAndPrintResponse(work_handle, ssid, password, 0);
        } else if (cmd == 8) {
            if (!connected) {
                std::cout << "Not connected. Connect first.\n";
                continue;
            }
            RequestIpAndPrintResponse(work_handle, 0);
        } else if (cmd == 9) {
            if (!connected) {
                std::cout << "Not connected. Connect first.\n";
                continue;
            }

            std::cout << "SSID prefix (empty for all): ";
            const std::string ssid_prefix = ReadParallelLine();
            std::cout << "Scan timeout_ms (empty for " << kDefaultWifiScanTimeoutMs << "): ";
            const std::string timeout_text = ReadParallelLine();
            int timeout_ms = kDefaultWifiScanTimeoutMs;
            if (!timeout_text.empty() && !ParseNonNegativeInteger(timeout_text.c_str(), &timeout_ms)) {
                std::cout << "Invalid timeout.\n";
                continue;
            }

            ScanWifiAndPrintResults(work_handle, ssid_prefix, timeout_ms);
        } else {
            std::cout << "Unknown command.\n";
        }
    }

    ensure_disconnected();
    running.store(false);
    scanner.join();

    omnible_destroy(work_handle);
    omnible_destroy(scan_handle);
    return exit_code;
}

}  // namespace

int main(int argc, char** argv) {
#if defined(_WIN32)
    // Scan results are raw UTF-8; switch the console to UTF-8 so Chinese SSIDs render
    // instead of being interpreted with the legacy ANSI codepage.
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    DemoAction action = DemoAction::List;
    int scan_timeout_ms = 5000;
    std::string service_uuid;
    std::string characteristic_uuid;
    std::string response_service_uuid;
    std::string response_characteristic_uuid;
    std::string notify_service_uuid;
    std::string notify_characteristic_uuid;
    std::string wifi_ssid;
    std::string wifi_password;
    std::string wifi_scan_prefix;
    std::vector<uint8_t> payload;
    int response_timeout_ms = kDefaultReadPollTimeoutMs;
    int response_delay_ms = 0;
    int notification_timeout_ms = kDefaultNotificationTimeoutMs;
    int business_timeout_ms = 0;
    int wifi_scan_timeout_ms = kDefaultWifiScanTimeoutMs;
    int stress_rounds = 0;
    int stress_delay_ms = 0;
    int stress_wifi_rounds = 0;
    int stress_wifi_timeout_ms = 0;
    int stress_wifi_delay_ms = 0;
    int stress_scan_rounds = 0;
    int stress_scan_timeout_ms = 0;
    int stress_scan_delay_ms = 0;

    if (argc >= 2 && std::string(argv[1]) == "--parallel") {
        int parallel_scan_timeout_ms = scan_timeout_ms;
        int parallel_connect_timeout_ms = kDefaultConnectTimeoutMs;
        if (argc >= 3 && !ParseInteger(argv[2], &parallel_scan_timeout_ms)) {
            PrintUsage();
            return 1;
        }
        if (argc >= 4 && !ParseInteger(argv[3], &parallel_connect_timeout_ms)) {
            PrintUsage();
            return 1;
        }
        if (argc > 4) {
            PrintUsage();
            return 1;
        }
        return RunParallelMode(parallel_scan_timeout_ms, parallel_connect_timeout_ms);
    }

    if (argc >= 2 && std::string(argv[1]) == "--scan") {
        if (argc == 3 && !ParseInteger(argv[2], &scan_timeout_ms)) {
            PrintUsage();
            return 1;
        }
        if (argc > 3) {
            PrintUsage();
            return 1;
        }
        action = DemoAction::Scan;
    } else {
        if (argc < 3) {
            PrintUsage();
            return 1;
        }

        if (argc >= 4) {
            const std::string action_text(argv[3]);
            if (action_text == "--read" && argc == 6) {
                action = DemoAction::Read;
                service_uuid = argv[4];
                characteristic_uuid = argv[5];
            } else if (action_text == "--write-request" && argc == 7) {
                action = DemoAction::WriteRequest;
                service_uuid = argv[4];
                characteristic_uuid = argv[5];
                if (!ParseHexPayload(argv[6], &payload)) {
                    std::cerr << "Invalid hex payload.\n";
                    PrintUsage();
                    return 1;
                }
            } else if (action_text == "--write-command" && argc == 7) {
                action = DemoAction::WriteCommand;
                service_uuid = argv[4];
                characteristic_uuid = argv[5];
                if (!ParseHexPayload(argv[6], &payload)) {
                    std::cerr << "Invalid hex payload.\n";
                    PrintUsage();
                    return 1;
                }
            } else if (action_text == "--write-request-poll-read" &&
                       ParseWritePollReadArguments(argc, argv, &service_uuid, &characteristic_uuid, &payload,
                                                   &response_service_uuid, &response_characteristic_uuid,
                                                   &response_timeout_ms)) {
                action = DemoAction::WriteRequestPollRead;
            } else if (action_text == "--write-request-read" &&
                       ParseWriteReadArguments(argc, argv, &service_uuid, &characteristic_uuid, &payload,
                                               &response_service_uuid, &response_characteristic_uuid,
                                               &response_delay_ms)) {
                action = DemoAction::WriteRequestRead;
            } else if (action_text == "--write-command-poll-read" &&
                       ParseWritePollReadArguments(argc, argv, &service_uuid, &characteristic_uuid, &payload,
                                                   &response_service_uuid, &response_characteristic_uuid,
                                                   &response_timeout_ms)) {
                action = DemoAction::WriteCommandPollRead;
            } else if (action_text == "--write-command-read" &&
                       ParseWriteReadArguments(argc, argv, &service_uuid, &characteristic_uuid, &payload,
                                               &response_service_uuid, &response_characteristic_uuid,
                                               &response_delay_ms)) {
                action = DemoAction::WriteCommandRead;
            } else if (action_text == "--write-request-notify" &&
                       ParseWriteNotifyArguments(argc, argv, &service_uuid, &characteristic_uuid, &payload,
                                                &notify_service_uuid, &notify_characteristic_uuid,
                                                &notification_timeout_ms)) {
                action = DemoAction::WriteRequestNotify;
            } else if (action_text == "--write-command-notify" &&
                       ParseWriteNotifyArguments(argc, argv, &service_uuid, &characteristic_uuid, &payload,
                                                &notify_service_uuid, &notify_characteristic_uuid,
                                                &notification_timeout_ms)) {
                action = DemoAction::WriteCommandNotify;
            } else if (action_text == "--write-request-notify-late" &&
                       ParseWriteNotifyArguments(argc, argv, &service_uuid, &characteristic_uuid, &payload,
                                                &notify_service_uuid, &notify_characteristic_uuid,
                                                &notification_timeout_ms)) {
                action = DemoAction::WriteRequestNotifyLate;
            } else if (action_text == "--write-command-notify-late" &&
                       ParseWriteNotifyArguments(argc, argv, &service_uuid, &characteristic_uuid, &payload,
                                                &notify_service_uuid, &notify_characteristic_uuid,
                                                &notification_timeout_ms)) {
                action = DemoAction::WriteCommandNotifyLate;
            } else if (action_text == "--configure-wifi" &&
                       ParseConfigureWifiArguments(argc, argv, &wifi_ssid, &wifi_password, &business_timeout_ms)) {
                action = DemoAction::ConfigureWifi;
            } else if (action_text == "--configure-wifi-request-ip" &&
                       ParseConfigureWifiArguments(argc, argv, &wifi_ssid, &wifi_password, &business_timeout_ms)) {
                action = DemoAction::ConfigureWifiRequestIp;
            } else if (action_text == "--configure-wifi-start" &&
                       ParseConfigureWifiStartArguments(argc, argv, &wifi_ssid, &wifi_password)) {
                action = DemoAction::ConfigureWifiStart;
            } else if (action_text == "--configure-wifi-notify" &&
                       ParseConfigureWifiArguments(argc, argv, &wifi_ssid, &wifi_password, &business_timeout_ms)) {
                action = DemoAction::ConfigureWifiNotify;
            } else if (action_text == "--check-wifi-result" && ParseCheckWifiResultArguments(argc)) {
                action = DemoAction::CheckWifiResult;
            } else if (action_text == "--request-ip" && ParseRequestIpArguments(argc, argv, &business_timeout_ms)) {
                action = DemoAction::RequestIp;
            } else if (action_text == "--scan-wifi" &&
                       ParseWifiScanArguments(argc, argv, &wifi_scan_prefix, &wifi_scan_timeout_ms)) {
                action = DemoAction::ScanWifi;
            } else if (action_text == "--stress" &&
                       ParseStressArguments(argc, argv, &stress_rounds, &stress_delay_ms)) {
                action = DemoAction::Stress;
            } else if (action_text == "--stress-configure-wifi" &&
                       ParseStressConfigureWifiArguments(argc, argv, &wifi_ssid, &wifi_password, &stress_wifi_rounds,
                                                         &stress_wifi_timeout_ms, &stress_wifi_delay_ms)) {
                action = DemoAction::StressConfigureWifi;
            } else if (action_text == "--stress-scan-wifi" &&
                       ParseStressScanWifiArguments(argc, argv, &stress_scan_rounds, &stress_scan_timeout_ms,
                                                    &stress_scan_delay_ms)) {
                action = DemoAction::StressScanWifi;
            } else {
                if (action_text == "--write-request" || action_text == "--write-command" ||
                    action_text == "--write-request-poll-read" || action_text == "--write-command-poll-read" ||
                    action_text == "--write-request-read" || action_text == "--write-command-read" ||
                    action_text == "--write-request-notify" || action_text == "--write-command-notify" ||
                    action_text == "--write-request-notify-late" || action_text == "--write-command-notify-late" ||
                    action_text == "--configure-wifi" || action_text == "--configure-wifi-request-ip" ||
                    action_text == "--configure-wifi-start" ||
                    action_text == "--configure-wifi-notify" || action_text == "--check-wifi-result" ||
                    action_text == "--request-ip" || action_text == "--scan-wifi" || action_text == "--stress" ||
                    action_text == "--stress-configure-wifi" || action_text == "--stress-scan-wifi") {
                    std::cerr << "Invalid command arguments.\n";
                }
                PrintUsage();
                return 1;
            }
        } else if (argc != 3) {
            PrintUsage();
            return 1;
        }
    }

    OmniBleHandle handle = nullptr;
    if (omnible_create(&handle) != OMNIBLE_STATUS_OK) {
        std::cerr << "Failed to create OmniBle session.\n";
        return 1;
    }

    auto cleanup = [&handle]() {
        if (handle != nullptr) {
            omnible_disconnect(handle);
            omnible_destroy(handle);
            handle = nullptr;
        }
    };

    if (action == DemoAction::Scan) {
        const int result = PrintScanResults(handle, scan_timeout_ms) ? 0 : 1;
        cleanup();
        return result;
    }

    if (action == DemoAction::Stress) {
        const std::string option(argv[1]);
        if (option != "--address") {
            PrintUsage();
            cleanup();
            return 1;
        }

        const int result = RunFixedDeviceStressTest(handle, argv[2], stress_rounds, stress_delay_ms) ? 0 : 1;
        cleanup();
        return result;
    }

    if (action == DemoAction::StressConfigureWifi) {
        const std::string option(argv[1]);
        if (option != "--address") {
            PrintUsage();
            cleanup();
            return 1;
        }

        const int result =
            RunConfigureWifiStressTest(handle, argv[2], wifi_ssid, wifi_password, stress_wifi_rounds,
                                       stress_wifi_timeout_ms, stress_wifi_delay_ms)
                ? 0
                : 1;
        cleanup();
        return result;
    }

    if (action == DemoAction::StressScanWifi) {
        const std::string option(argv[1]);
        if (option != "--address") {
            PrintUsage();
            cleanup();
            return 1;
        }

        const int result =
            RunScanWifiStressTest(handle, argv[2], stress_scan_rounds, stress_scan_timeout_ms, stress_scan_delay_ms)
                ? 0
                : 1;
        cleanup();
        return result;
    }

    OmniBleStatus status = OMNIBLE_STATUS_INVALID_ARGUMENT;
    const std::string option(argv[1]);
    if (option == "--name") {
        status = omnible_connect_by_name(handle, argv[2], kDefaultConnectTimeoutMs);
    } else if (option == "--address") {
        status = omnible_connect_by_address(handle, argv[2], kDefaultConnectTimeoutMs);
    } else {
        PrintUsage();
        cleanup();
        return 1;
    }

    if (status != OMNIBLE_STATUS_OK) {
        std::cerr << "Connect failed: " << ReadLastError(handle) << "\n";
        cleanup();
        return 1;
    }

    uint16_t mtu = 0;
    if (omnible_get_mtu(handle, &mtu) == OMNIBLE_STATUS_OK) {
        std::cout << "Connected. MTU = " << mtu << "\n";
    }

    if (!PrintCharacteristics(handle)) {
        cleanup();
        return 1;
    }

    if (action == DemoAction::Read) {
        if (!ReadAndPrintCharacteristic(handle, service_uuid, characteristic_uuid, "Read")) {
            cleanup();
            return 1;
        }
    } else if (action == DemoAction::WriteRequest) {
        status = omnible_write_request(handle, service_uuid.c_str(), characteristic_uuid.c_str(), payload.data(),
                                        payload.size());
        if (status != OMNIBLE_STATUS_OK) {
            std::cerr << "Write request failed: " << ReadLastError(handle) << "\n";
            cleanup();
            return 1;
        }

        std::cout << "Write request succeeded for " << service_uuid << " / " << characteristic_uuid << ".\n";
    } else if (action == DemoAction::WriteCommand) {
        status = omnible_write_command(handle, service_uuid.c_str(), characteristic_uuid.c_str(), payload.data(),
                                        payload.size());
        if (status != OMNIBLE_STATUS_OK) {
            std::cerr << "Write command failed: " << ReadLastError(handle) << "\n";
            cleanup();
            return 1;
        }

        std::cout << "Write command succeeded for " << service_uuid << " / " << characteristic_uuid << ".\n";
    } else if (action == DemoAction::WriteRequestPollRead || action == DemoAction::WriteCommandPollRead) {
        if (action == DemoAction::WriteRequestPollRead) {
            status = omnible_write_request(handle, service_uuid.c_str(), characteristic_uuid.c_str(), payload.data(),
                                            payload.size());
        } else {
            status = omnible_write_command(handle, service_uuid.c_str(), characteristic_uuid.c_str(), payload.data(),
                                            payload.size());
        }

        if (status != OMNIBLE_STATUS_OK) {
            const std::string write_error = ReadLastError(handle);
            if (IsUnexpectedTimeWinRtError(write_error)) {
                std::cerr << "Write returned a WinRT unexpected-time error, but the device may still have received the"
                             " payload. Continuing to poll read the response.\n";
            } else {
                std::cerr << (action == DemoAction::WriteRequestPollRead ? "Write request failed: "
                                                                         : "Write command failed: ")
                          << write_error << "\n";
                cleanup();
                return 1;
            }
        } else {
            std::cout << (action == DemoAction::WriteRequestPollRead ? "Write request" : "Write command")
                      << " succeeded for " << service_uuid << " / " << characteristic_uuid << ".\n";
        }

        std::cout << "Polling read response for up to " << response_timeout_ms << " ms on "
                  << response_service_uuid << " / " << response_characteristic_uuid << ".\n";
        if (!PollReadAndPrintCharacteristic(handle, response_service_uuid, response_characteristic_uuid,
                                            response_timeout_ms, "Response read")) {
            cleanup();
            return 1;
        }
    } else if (action == DemoAction::WriteRequestRead || action == DemoAction::WriteCommandRead) {
        if (action == DemoAction::WriteRequestRead) {
            status = omnible_write_request(handle, service_uuid.c_str(), characteristic_uuid.c_str(), payload.data(),
                                            payload.size());
        } else {
            status = omnible_write_command(handle, service_uuid.c_str(), characteristic_uuid.c_str(), payload.data(),
                                            payload.size());
        }

        if (status != OMNIBLE_STATUS_OK) {
            const std::string write_error = ReadLastError(handle);
            if (IsUnexpectedTimeWinRtError(write_error)) {
                std::cerr << "Write returned a WinRT unexpected-time error, but the device may still have received the"
                             " payload. Continuing to read the response.\n";
                if (response_delay_ms > 0) {
                    std::cout << "Waiting " << response_delay_ms << " ms before reading response.\n";
                    std::this_thread::sleep_for(std::chrono::milliseconds(response_delay_ms));
                }

                if (!ReadAndPrintCharacteristic(handle, response_service_uuid, response_characteristic_uuid,
                                                "Response read")) {
                    cleanup();
                    return 1;
                }
                cleanup();
                return 0;
            }

            std::cerr << (action == DemoAction::WriteRequestRead ? "Write request failed: " : "Write command failed: ")
                      << write_error << "\n";
            cleanup();
            return 1;
        }

        std::cout << (action == DemoAction::WriteRequestRead ? "Write request" : "Write command")
                  << " succeeded for " << service_uuid << " / " << characteristic_uuid << ".\n";
        if (response_delay_ms > 0) {
            std::cout << "Waiting " << response_delay_ms << " ms before reading response.\n";
            std::this_thread::sleep_for(std::chrono::milliseconds(response_delay_ms));
        }

        if (!ReadAndPrintCharacteristic(handle, response_service_uuid, response_characteristic_uuid, "Response read")) {
            cleanup();
            return 1;
        }
    } else if (action == DemoAction::WriteRequestNotify || action == DemoAction::WriteCommandNotify) {
        std::cout << "Waiting up to " << notification_timeout_ms << " ms for notification/indication on "
                  << notify_service_uuid << " / " << notify_characteristic_uuid << ".\n";
        if (!WriteAndPrintNotification(handle, action == DemoAction::WriteRequestNotify, service_uuid,
                                       characteristic_uuid, payload, notify_service_uuid, notify_characteristic_uuid,
                                       notification_timeout_ms)) {
            cleanup();
            return 1;
        }
    } else if (action == DemoAction::WriteRequestNotifyLate || action == DemoAction::WriteCommandNotifyLate) {
        if (action == DemoAction::WriteRequestNotifyLate) {
            status = omnible_write_request(handle, service_uuid.c_str(), characteristic_uuid.c_str(), payload.data(),
                                            payload.size());
        } else {
            status = omnible_write_command(handle, service_uuid.c_str(), characteristic_uuid.c_str(), payload.data(),
                                            payload.size());
        }

        if (status != OMNIBLE_STATUS_OK) {
            const std::string write_error = ReadLastError(handle);
            if (IsUnexpectedTimeWinRtError(write_error)) {
                std::cerr << "Write returned a WinRT unexpected-time error, but the device may still have received the"
                             " payload. Continuing with late notification subscription.\n";
            } else {
                std::cerr << (action == DemoAction::WriteRequestNotifyLate ? "Write request failed: "
                                                                           : "Write command failed: ")
                          << write_error << "\n";
                cleanup();
                return 1;
            }
        } else {
            std::cout << (action == DemoAction::WriteRequestNotifyLate ? "Write request" : "Write command")
                      << " succeeded for " << service_uuid << " / " << characteristic_uuid << ".\n";
        }

        std::cout << "Subscribing after the write and waiting up to " << notification_timeout_ms
                  << " ms for notification/indication on " << notify_service_uuid << " / "
                  << notify_characteristic_uuid << ".\n";
        if (!WaitAndPrintNotification(handle, notify_service_uuid, notify_characteristic_uuid,
                                      notification_timeout_ms)) {
            cleanup();
            return 1;
        }
    } else if (action == DemoAction::ConfigureWifi) {
        if (!ConfigureWifiAndPrintResponse(handle, wifi_ssid, wifi_password, business_timeout_ms)) {
            cleanup();
            return 1;
        }
    } else if (action == DemoAction::ConfigureWifiRequestIp) {
        if (!ConfigureWifiAndWaitForIp(handle, wifi_ssid, wifi_password, business_timeout_ms)) {
            cleanup();
            return 1;
        }
    } else if (action == DemoAction::ConfigureWifiStart) {
        if (!ConfigureWifiStart(handle, wifi_ssid, wifi_password)) {
            cleanup();
            return 1;
        }
    } else if (action == DemoAction::ConfigureWifiNotify) {
        if (!ConfigureWifiAndWaitForNotificationResponse(handle, wifi_ssid, wifi_password, business_timeout_ms)) {
            cleanup();
            return 1;
        }
    } else if (action == DemoAction::CheckWifiResult) {
        if (!CheckWifiResultAndPrintResponse(handle)) {
            cleanup();
            return 1;
        }
    } else if (action == DemoAction::RequestIp) {
        if (!RequestIpAndPrintResponse(handle, business_timeout_ms)) {
            cleanup();
            return 1;
        }
    } else if (action == DemoAction::ScanWifi) {
        if (!ScanWifiAndPrintResults(handle, wifi_scan_prefix, wifi_scan_timeout_ms)) {
            cleanup();
            return 1;
        }
    }

    cleanup();
    return 0;
}
