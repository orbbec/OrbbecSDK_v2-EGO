#include "platform/linux/LinuxSupport.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <map>

namespace omnible { namespace ble { namespace linux_support {
namespace {

int HexValue(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return 10 + ch - 'a';
    if (ch >= 'A' && ch <= 'F') return 10 + ch - 'A';
    return -1;
}

std::string Lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

// Separes the UUID into hexadecimal nibbles. Returns false unless exactly 4 or
// 32 hex digits remain, which is the only shape BlueZ emits.
bool UuidDigits(const std::string& input, std::string* digits) {
    if (digits == nullptr) return false;
    std::string result;
    result.reserve(input.size());
    for (std::size_t index = 0; index < input.size(); ++index) {
        const unsigned char ch = static_cast<unsigned char>(input[index]);
        if (ch == '-') continue;
        if (!std::isxdigit(ch)) return false;
        result.push_back(static_cast<char>(std::tolower(ch)));
    }
    if (result.size() != 4 && result.size() != 32) return false;
    *digits = result;
    return true;
}

}  // namespace

std::string NormalizeAddress(const std::string& input) {
    std::string hex;
    hex.reserve(12);
    for (std::size_t index = 0; index < input.size(); ++index) {
        const unsigned char ch = static_cast<unsigned char>(input[index]);
        if (ch == ':' || ch == '-') continue;
        if (!std::isxdigit(ch)) return std::string();
        hex.push_back(static_cast<char>(std::toupper(ch)));
    }
    if (hex.size() != 12) return std::string();

    std::string formatted;
    formatted.reserve(17);
    for (std::size_t index = 0; index < 12; index += 2) {
        if (index != 0) formatted.push_back(':');
        formatted.push_back(hex[index]);
        formatted.push_back(hex[index + 1]);
    }
    return formatted;
}

bool AddressToLittleEndian(const std::string& input, std::uint8_t out[6]) {
    if (out == nullptr) return false;
    const std::string normalized = NormalizeAddress(input);
    if (normalized.size() != 17) return false;
    for (std::size_t index = 0; index < 6; ++index) {
        const int high = HexValue(normalized[index * 3]);
        const int low = HexValue(normalized[index * 3 + 1]);
        if (high < 0 || low < 0) return false;
        // BlueZ displays the most significant octet first; the kernel expects
        // the least significant octet first.
        out[5 - index] = static_cast<std::uint8_t>((high << 4) | low);
    }
    return true;
}

std::string NormalizeUuid(const std::string& input) {
    std::string normalized;
    normalized.reserve(input.size());
    for (std::size_t index = 0; index < input.size(); ++index) {
        const unsigned char ch = static_cast<unsigned char>(input[index]);
        if (ch == '-') continue;
        normalized.push_back(static_cast<char>(std::tolower(ch)));
    }
    return normalized;
}

bool UuidTo16(const std::string& input, std::uint16_t* value) {
    if (value == nullptr) return false;
    std::string digits;
    if (!UuidDigits(input, &digits)) return false;

    if (digits.size() == 4) {
        std::uint16_t parsed = 0;
        for (std::size_t index = 0; index < 4; ++index) {
            const int nibble = HexValue(digits[index]);
            if (nibble < 0) return false;
            parsed = static_cast<std::uint16_t>((parsed << 4) | nibble);
        }
        *value = parsed;
        return true;
    }

    static const char kBaseSuffix[] = "00001000800000805f9b34fb";
    if (digits.compare(0, 4, "0000") != 0 ||
        digits.compare(8, sizeof(kBaseSuffix) - 1, kBaseSuffix) != 0) {
        return false;
    }

    std::uint16_t parsed = 0;
    for (std::size_t index = 4; index < 8; ++index) {
        const int nibble = HexValue(digits[index]);
        if (nibble < 0) return false;
        parsed = static_cast<std::uint16_t>((parsed << 4) | nibble);
    }
    *value = parsed;
    return true;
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

bool HasProperty(std::uint8_t properties, std::uint8_t flag) {
    return (properties & flag) != 0;
}

ErrorCode MapBluezErrorName(const std::string& name) {
    static const std::map<std::string, ErrorCode> kMapping = {
        {"org.bluez.Error.NotReady", ErrorCode::BluetoothUnavailable},
        {"org.bluez.Error.NotPowered", ErrorCode::BluetoothUnavailable},
        {"org.bluez.Error.NotSupported", ErrorCode::NotSupported},
        {"org.bluez.Error.NotConnected", ErrorCode::NotConnected},
        {"org.bluez.Error.NotAuthorized", ErrorCode::NotSupported},
        {"org.bluez.Error.NotPermitted", ErrorCode::NotSupported},
        {"org.bluez.Error.DoesNotExist", ErrorCode::DeviceNotFound},
        {"org.bluez.Error.InvalidArguments", ErrorCode::InvalidArgument},
        {"org.bluez.Error.InProgress", ErrorCode::Busy},
        {"org.bluez.Error.AlreadyExists", ErrorCode::Busy},
        {"org.bluez.Error.AlreadyConnected", ErrorCode::Busy},
        {"org.bluez.Error.Failed", ErrorCode::OperationFailed},
        {"org.bluez.Error.Rejected", ErrorCode::OperationFailed},
        {"org.bluez.Error.Canceled", ErrorCode::Cancelled},
        {"org.bluez.Error.OutOfMemory", ErrorCode::OperationFailed},
        {"org.freedesktop.DBus.Error.ServiceUnknown", ErrorCode::BluetoothUnavailable},
        {"org.freedesktop.DBus.Error.NoReply", ErrorCode::Timeout},
        {"org.freedesktop.DBus.Error.TimedOut", ErrorCode::Timeout},
        {"org.freedesktop.DBus.Error.UnknownObject", ErrorCode::DeviceNotFound},
        {"org.freedesktop.DBus.Error.UnknownMethod", ErrorCode::NotSupported},
    };
    const std::map<std::string, ErrorCode>::const_iterator found = kMapping.find(name);
    if (found != kMapping.end()) return found->second;
    return ErrorCode::OperationFailed;
}

ErrorCode MapSocketErrno(int error_number) {
    switch (error_number) {
        case 0: return ErrorCode::OperationFailed;
        case EACCES:
        case EPERM: return ErrorCode::NotSupported;
        case EADDRINUSE:
        case EAGAIN:
        case EALREADY:
        case EINPROGRESS: return ErrorCode::Busy;
        case ETIMEDOUT: return ErrorCode::Timeout;
        case ECONNREFUSED:
        case ECONNRESET:
        case ENOTCONN: return ErrorCode::NotConnected;
#ifdef ESHUTDOWN
        case ESHUTDOWN: return ErrorCode::NotConnected;
#endif
#ifdef ENODEV
        case ENODEV: return ErrorCode::BluetoothUnavailable;
#endif
#ifdef ENXIO
        case ENXIO: return ErrorCode::DeviceNotFound;
#endif
#ifdef EHOSTDOWN
        case EHOSTDOWN:
#endif
#ifdef EHOSTUNREACH
        case EHOSTUNREACH:
#endif
        case ENOENT: return ErrorCode::DeviceNotFound;
        case ENOSYS:
        case EOPNOTSUPP:
            return ErrorCode::NotSupported;
        default: return ErrorCode::OperationFailed;
    }
}

AddressType ParseBluezAddressType(const std::string& value) {
    const std::string normalized = Lower(value);
    if (normalized == "public") return AddressType::Public;
    if (normalized == "random") return AddressType::Random;
    return AddressType::Unknown;
}

std::uint16_t ReadLe16(const std::uint8_t* data) {
    if (data == nullptr) return 0;
    return static_cast<std::uint16_t>(data[0]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[1]) << 8);
}

} } }  // namespace omnible::ble::linux_support
