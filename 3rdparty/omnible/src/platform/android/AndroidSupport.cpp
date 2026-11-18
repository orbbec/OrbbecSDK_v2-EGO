#include "platform/android/AndroidSupport.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>

namespace omnible { namespace ble { namespace android_support {
namespace {

std::vector<std::string> Split(const std::string& value, char separator) {
    std::vector<std::string> parts;
    std::string current;
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (value[index] == separator) {
            parts.push_back(current);
            current.clear();
        } else {
            current.push_back(value[index]);
        }
    }
    parts.push_back(current);
    return parts;
}

}  // namespace

std::string NormalizeUuid(const std::string& input) {
    std::string digits;
    digits.reserve(input.size());
    for (std::size_t index = 0; index < input.size(); ++index) {
        const unsigned char ch = static_cast<unsigned char>(input[index]);
        if (ch == '-') continue;
        if (!std::isxdigit(ch)) return std::string();
        digits.push_back(static_cast<char>(std::tolower(ch)));
    }
    if (digits.size() == 4) return "0000" + digits + "00001000800000805f9b34fb";
    if (digits.size() == 32) return digits;
    return std::string();
}

std::string Uuid16ToString(std::uint16_t value) {
    static const char kDigits[] = "0123456789abcdef";
    std::string uuid = "0000";
    uuid.push_back(kDigits[(value >> 12) & 0x0f]);
    uuid.push_back(kDigits[(value >> 8) & 0x0f]);
    uuid.push_back(kDigits[(value >> 4) & 0x0f]);
    uuid.push_back(kDigits[value & 0x0f]);
    uuid += "-0000-1000-8000-00805f9b34fb";
    return uuid;
}

std::string FormatAddress(const std::string& input) {
    std::string hex;
    hex.reserve(12);
    for (std::size_t index = 0; index < input.size(); ++index) {
        const unsigned char ch = static_cast<unsigned char>(input[index]);
        if (ch == ':' || ch == '-') continue;
        if (!std::isxdigit(ch)) return std::string();
        hex.push_back(static_cast<char>(std::toupper(ch)));
    }
    if (hex.size() != 12) return std::string();
    std::string result;
    result.reserve(17);
    for (std::size_t index = 0; index < 12; index += 2) {
        if (index != 0) result.push_back(':');
        result.push_back(hex[index]);
        result.push_back(hex[index + 1]);
    }
    return result;
}

ErrorCode MapGattStatus(int status) {
    switch (status) {
        case 0:
        case 13: return ErrorCode::OperationFailed;
        case 8:
        case 19:
        case 22:
        case 62: return ErrorCode::NotConnected;
        case 133: return ErrorCode::OperationFailed;
        case 137: return ErrorCode::OperationFailed;
        default: return ErrorCode::OperationFailed;
    }
}

bool HasProperty(std::uint8_t properties, std::uint8_t flag) {
    return (properties & flag) != 0;
}

bool DecodeServicesPayload(const std::string& payload, std::vector<ServiceInfo>* services) {
    if (services == nullptr) return false;
    services->clear();
    std::map<std::string, std::size_t> index;
    const std::vector<std::string> lines = Split(payload, '\n');
    for (std::size_t line = 0; line < lines.size(); ++line) {
        if (lines[line].empty()) continue;
        const std::vector<std::string> fields = Split(lines[line], '|');
        if (fields.size() != 3) return false;
        const std::string service_uuid = NormalizeUuid(fields[0]);
        const std::string characteristic_uuid = NormalizeUuid(fields[1]);
        if (service_uuid.empty() || characteristic_uuid.empty()) return false;
        const long properties = std::strtol(fields[2].c_str(), nullptr, 10);
        if (properties < 0 || properties > 255) return false;

        std::map<std::string, std::size_t>::iterator found = index.find(service_uuid);
        if (found == index.end()) {
            ServiceInfo service;
            service.uuid = service_uuid;
            services->push_back(service);
            index[service_uuid] = services->size() - 1;
            found = index.find(service_uuid);
        }
        CharacteristicInfo characteristic;
        characteristic.id.service_uuid = service_uuid;
        characteristic.id.characteristic_uuid = characteristic_uuid;
        const std::uint8_t bits = static_cast<std::uint8_t>(properties);
        characteristic.can_read = HasProperty(bits, 0x02);
        characteristic.can_write_command = HasProperty(bits, 0x04);
        characteristic.can_write_request = HasProperty(bits, 0x08);
        characteristic.can_notify = HasProperty(bits, 0x10);
        characteristic.can_indicate = HasProperty(bits, 0x20);
        (*services)[found->second].characteristics.push_back(characteristic);
    }
    return true;
}

} } }  // namespace omnible::ble::android_support