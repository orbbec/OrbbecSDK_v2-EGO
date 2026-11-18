#include "platform/apple/CoreBluetoothSupport.h"

#include <cctype>

namespace omnible { namespace ble { namespace apple_support {
namespace {

std::string Digits(const std::string& input, bool* valid) {
    std::string digits;
    digits.reserve(input.size());
    for (std::size_t index = 0; index < input.size(); ++index) {
        const unsigned char ch = static_cast<unsigned char>(input[index]);
        if (ch == '-' || ch == ' ' || ch == '{' || ch == '}') continue;
        if (!std::isxdigit(ch)) {
            if (valid != nullptr) *valid = false;
            return std::string();
        }
        digits.push_back(static_cast<char>(std::tolower(ch)));
    }
    return digits;
}

}  // namespace

std::string NormalizeUuid(const std::string& input) {
    bool valid = true;
    const std::string digits = Digits(input, &valid);
    if (!valid) return std::string();
    if (digits.size() == 4) return "0000" + digits + "00001000800000805f9b34fb";
    if (digits.size() == 8) return digits + "00001000800000805f9b34fb";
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

std::string OpaqueId(const std::string& input) {
    return input.empty() ? std::string("apple-unknown") : input;
}

bool UuidEquals(const std::string& left, const std::string& right) {
    const std::string normalized_left = NormalizeUuid(left);
    const std::string normalized_right = NormalizeUuid(right);
    return !normalized_left.empty() && normalized_left == normalized_right;
}

CharacteristicInfo CharacteristicFromProperties(const CharacteristicId& id, std::uint32_t properties) {
    CharacteristicInfo info;
    info.id = id;
    // Matches CBCharacteristicProperties: read=0x02, write=0x08,
    // writeWithoutResponse=0x04, notify=0x10, indicate=0x20.
    info.can_read = (properties & 0x02u) != 0;
    info.can_write_command = (properties & 0x04u) != 0;
    info.can_write_request = (properties & 0x08u) != 0;
    info.can_notify = (properties & 0x10u) != 0;
    info.can_indicate = (properties & 0x20u) != 0;
    return info;
}

bool IsManagerPoweredOn(int state) {
    // CBManagerStatePoweredOn is 5 in every Apple SDK version that ships
    // CoreBluetooth, but the value is checked explicitly and not assumed.
    return state == 5;
}

} } }  // namespace omnible::ble::apple_support