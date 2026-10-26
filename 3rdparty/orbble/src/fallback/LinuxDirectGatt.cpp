#include "LinuxDirectGatt.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <functional>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <utility>

#include <bluetooth/bluetooth.h>
#include <bluetooth/l2cap.h>

namespace OrbBle {
namespace LinuxDirect {
namespace {

constexpr uint16_t kAttCid = 4;
constexpr uint16_t kDefaultAttMtu = 23;
constexpr uint16_t kRequestedAttMtu = 128;
constexpr uint16_t kFirstAttributeHandle = 0x0001;
constexpr uint16_t kLastAttributeHandle = 0xffff;
constexpr uint16_t kPrimaryServiceUuid = 0x2800;
constexpr uint16_t kCharacteristicDeclarationUuid = 0x2803;
constexpr uint16_t kClientCharacteristicConfigurationUuid = 0x2902;
constexpr uint8_t kPropertyRead = 0x02;
constexpr uint8_t kPropertyWriteWithoutResponse = 0x04;
constexpr uint8_t kPropertyWrite = 0x08;
constexpr uint8_t kPropertyNotify = 0x10;
constexpr uint8_t kPropertyIndicate = 0x20;

constexpr uint8_t kAttErrorResponse = 0x01;
constexpr uint8_t kAttExchangeMtuRequest = 0x02;
constexpr uint8_t kAttExchangeMtuResponse = 0x03;
constexpr uint8_t kAttFindInformationRequest = 0x04;
constexpr uint8_t kAttFindInformationResponse = 0x05;
constexpr uint8_t kAttReadByTypeRequest = 0x08;
constexpr uint8_t kAttReadByTypeResponse = 0x09;
constexpr uint8_t kAttReadRequest = 0x0a;
constexpr uint8_t kAttReadResponse = 0x0b;
constexpr uint8_t kAttReadBlobRequest = 0x0c;
constexpr uint8_t kAttReadBlobResponse = 0x0d;
constexpr uint8_t kAttReadByGroupTypeRequest = 0x10;
constexpr uint8_t kAttReadByGroupTypeResponse = 0x11;
constexpr uint8_t kAttWriteRequest = 0x12;
constexpr uint8_t kAttWriteResponse = 0x13;
constexpr uint8_t kAttHandleValueNotification = 0x1b;
constexpr uint8_t kAttHandleValueIndication = 0x1d;
constexpr uint8_t kAttHandleValueConfirmation = 0x1e;
constexpr uint8_t kAttWriteCommand = 0x52;

constexpr uint8_t kAttErrorInvalidHandle = 0x01;
constexpr uint8_t kAttErrorAttributeNotFound = 0x0a;
constexpr uint8_t kAttErrorAttributeNotLong = 0x0b;
constexpr int kLinkFailureMaxAttempts = 3;
constexpr int kLinkFailureRetryDelayMs = 500;
constexpr char kHandleCacheMagic[] = "ORBBLE_LINUX_DIRECT_GATT_CACHE_V1";

const char kProtocolServiceUuid[] = "0000ffe0-0000-1000-8000-00805f9b34fb";
const char kProtocolCharacteristicUuid[] = "0000ff03-0000-1000-8000-00805f9b34fb";
const char kClientCharacteristicConfigurationUuidString[] = "00002902-0000-1000-8000-00805f9b34fb";

class BluetoothSocketError : public Error {
  public:
    explicit BluetoothSocketError(int error_code)
        : Error(BuildMessage(error_code)), error_code(error_code) {}

    int error_code;

  private:
    static std::string BuildMessage(int error_code) {
        return std::string("Bluetooth socket failed: ") + std::strerror(error_code) +
               " (errno=" + std::to_string(error_code) + ").";
    }
};

class LinkEstablishmentError : public Error {
  public:
    LinkEstablishmentError()
        : Error("LE link establishment failed (kernel Bluetooth socket error ENOSYS/38).") {}
};

uint16_t ReadLe16(const uint8_t* data) {
    return static_cast<uint16_t>(data[0]) | static_cast<uint16_t>(static_cast<uint16_t>(data[1]) << 8);
}

void AppendLe16(std::vector<uint8_t>* output, uint16_t value) {
    output->push_back(static_cast<uint8_t>(value & 0xffu));
    output->push_back(static_cast<uint8_t>((value >> 8) & 0xffu));
}

std::string NormalizeUuid(std::string uuid) {
    std::string normalized;
    normalized.reserve(uuid.size());
    for (unsigned char ch : uuid) {
        if (ch != '-') {
            normalized.push_back(static_cast<char>(std::tolower(ch)));
        }
    }
    return normalized;
}

std::string NormalizeAddressForCacheFileName(const std::string& address) {
    std::string normalized;
    normalized.reserve(address.size());
    for (unsigned char ch : address) {
        if (std::isxdigit(ch)) {
            normalized.push_back(static_cast<char>(std::toupper(ch)));
        }
    }
    return normalized;
}

const char* AddressTypeToken(AddressType address_type) noexcept {
    return address_type == AddressType::Random ? "random" : "public";
}

bool IsFalseLikeEnvValue(const char* value) {
    if (value == nullptr) {
        return false;
    }

    const std::string normalized = NormalizeUuid(value);
    return normalized == "0" || normalized == "false" || normalized == "off" || normalized == "no" ||
           normalized == "disable" || normalized == "disabled";
}

int HexValue(char ch) {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return 10 + ch - 'a';
    }
    if (ch >= 'A' && ch <= 'F') {
        return 10 + ch - 'A';
    }
    return -1;
}

uint8_t ParseHexByte(char high, char low) {
    const int high_value = HexValue(high);
    const int low_value = HexValue(low);
    if (high_value < 0 || low_value < 0) {
        throw Error("Invalid hexadecimal text.");
    }
    return static_cast<uint8_t>((high_value << 4) | low_value);
}

bool TryParseBluetoothBaseUuid16(const std::string& uuid, uint16_t* value) {
    if (value == nullptr) {
        return false;
    }

    const std::string normalized = NormalizeUuid(uuid);
    auto parse_uuid16 = [](const std::string& text, size_t offset, uint16_t* output) {
        const int b0 = HexValue(text[offset]);
        const int b1 = HexValue(text[offset + 1]);
        const int b2 = HexValue(text[offset + 2]);
        const int b3 = HexValue(text[offset + 3]);
        if (b0 < 0 || b1 < 0 || b2 < 0 || b3 < 0) {
            return false;
        }
        *output = static_cast<uint16_t>((b0 << 12) | (b1 << 8) | (b2 << 4) | b3);
        return true;
    };

    if (normalized.size() == 4) {
        return parse_uuid16(normalized, 0, value);
    }

    const std::string suffix = "00001000800000805f9b34fb";
    if (normalized.size() != 32 || normalized.compare(8, suffix.size(), suffix) != 0 ||
        normalized.compare(0, 4, "0000") != 0) {
        return false;
    }

    return parse_uuid16(normalized, 4, value);
}

std::vector<uint8_t> UuidToAttBytes(const std::string& uuid) {
    uint16_t uuid16 = 0;
    if (TryParseBluetoothBaseUuid16(uuid, &uuid16)) {
        return {static_cast<uint8_t>(uuid16 & 0xffu), static_cast<uint8_t>((uuid16 >> 8) & 0xffu)};
    }

    const std::string normalized = NormalizeUuid(uuid);
    if (normalized.size() != 32) {
        throw Error("Invalid UUID string: " + uuid);
    }

    std::vector<uint8_t> canonical;
    canonical.reserve(16);
    for (size_t index = 0; index < normalized.size(); index += 2) {
        canonical.push_back(ParseHexByte(normalized[index], normalized[index + 1]));
    }
    std::reverse(canonical.begin(), canonical.end());
    return canonical;
}

std::vector<uint8_t> BluetoothBaseUuid16ToAtt128(uint16_t uuid16) {
    std::vector<uint8_t> canonical = {
        0x00,
        0x00,
        static_cast<uint8_t>((uuid16 >> 8) & 0xffu),
        static_cast<uint8_t>(uuid16 & 0xffu),
        0x00,
        0x00,
        0x10,
        0x00,
        0x80,
        0x00,
        0x00,
        0x80,
        0x5f,
        0x9b,
        0x34,
        0xfb,
    };
    std::reverse(canonical.begin(), canonical.end());
    return canonical;
}

std::string UuidFromAttBytes(const uint8_t* data, size_t size) {
    if (size == 2) {
        std::ostringstream stream;
        stream << "0000";
        const uint16_t value = ReadLe16(data);
        constexpr char digits[] = "0123456789abcdef";
        stream << digits[(value >> 12) & 0x0f] << digits[(value >> 8) & 0x0f]
               << digits[(value >> 4) & 0x0f] << digits[value & 0x0f];
        stream << "-0000-1000-8000-00805f9b34fb";
        return stream.str();
    }

    if (size != 16) {
        return {};
    }

    uint8_t canonical[16] = {};
    for (size_t index = 0; index < 16; ++index) {
        canonical[index] = data[15 - index];
    }

    constexpr char digits[] = "0123456789abcdef";
    std::string uuid;
    uuid.reserve(36);
    for (size_t index = 0; index < 16; ++index) {
        if (index == 4 || index == 6 || index == 8 || index == 10) {
            uuid.push_back('-');
        }
        uuid.push_back(digits[(canonical[index] >> 4) & 0x0f]);
        uuid.push_back(digits[canonical[index] & 0x0f]);
    }
    return uuid;
}

bool UuidMatches(const uint8_t* data, size_t size, const std::string& expected_uuid) {
    const std::vector<uint8_t> expected = UuidToAttBytes(expected_uuid);
    if (expected.size() == size && std::equal(expected.begin(), expected.end(), data)) {
        return true;
    }

    uint16_t expected_uuid16 = 0;
    if (size == 16 && TryParseBluetoothBaseUuid16(expected_uuid, &expected_uuid16)) {
        const std::vector<uint8_t> expanded = BluetoothBaseUuid16ToAtt128(expected_uuid16);
        return expanded.size() == size && std::equal(expanded.begin(), expanded.end(), data);
    }

    return false;
}

bool MatchesCharacteristic(const Connection::CharacteristicHandle& characteristic, const std::string& service_uuid,
                           const std::string& characteristic_uuid) {
    return NormalizeUuid(characteristic.service_uuid) == NormalizeUuid(service_uuid) &&
           NormalizeUuid(characteristic.characteristic_uuid) == NormalizeUuid(characteristic_uuid);
}

void UpsertCharacteristic(std::vector<Connection::CharacteristicHandle>* characteristics,
                          Connection::CharacteristicHandle characteristic) {
    if (characteristics == nullptr) {
        return;
    }

    for (auto& existing : *characteristics) {
        if (MatchesCharacteristic(existing, characteristic.service_uuid, characteristic.characteristic_uuid)) {
            existing = std::move(characteristic);
            return;
        }
    }

    characteristics->push_back(std::move(characteristic));
}

bool ParseUnsignedText(const std::string& text, unsigned long* value) {
    if (value == nullptr || text.empty()) {
        return false;
    }

    char* end = nullptr;
    errno = 0;
    const unsigned long parsed = std::strtoul(text.c_str(), &end, 0);
    if (errno == ERANGE || end == text.c_str() || (end != nullptr && *end != '\0')) {
        return false;
    }

    *value = parsed;
    return true;
}

std::string ParentDirectory(const std::string& path) {
    const size_t last_separator = path.find_last_of('/');
    if (last_separator == std::string::npos) {
        return {};
    }
    if (last_separator == 0) {
        return "/";
    }
    return path.substr(0, last_separator);
}

bool EnsureDirectoryExists(const std::string& path) {
    if (path.empty()) {
        return false;
    }

    struct stat info {};
    if (stat(path.c_str(), &info) == 0) {
        return S_ISDIR(info.st_mode);
    }

    const std::string parent = ParentDirectory(path);
    if (!parent.empty() && parent != path && !EnsureDirectoryExists(parent)) {
        return false;
    }

    if (mkdir(path.c_str(), 0700) == 0) {
        return true;
    }
    if (errno != EEXIST) {
        return false;
    }

    if (stat(path.c_str(), &info) == 0) {
        return S_ISDIR(info.st_mode);
    }
    return false;
}

std::string ResolveHandleCacheRootDirectory() {
    const char* cache_enabled = std::getenv("ORBBLE_LINUX_HANDLE_CACHE");
    if (cache_enabled != nullptr && IsFalseLikeEnvValue(cache_enabled)) {
        return {};
    }

    const char* override_directory = std::getenv("ORBBLE_LINUX_HANDLE_CACHE_DIR");
    if (override_directory != nullptr && override_directory[0] != '\0') {
        return override_directory;
    }

    const char* xdg_cache_home = std::getenv("XDG_CACHE_HOME");
    if (xdg_cache_home != nullptr && xdg_cache_home[0] != '\0') {
        return std::string(xdg_cache_home) + "/orbble";
    }

    const char* home_directory = std::getenv("HOME");
    if (home_directory != nullptr && home_directory[0] != '\0') {
        return std::string(home_directory) + "/.cache/orbble";
    }

    return {};
}

std::string HandleCacheFilePath(const std::string& address, AddressType address_type) {
    const std::string cache_root = ResolveHandleCacheRootDirectory();
    const std::string normalized_address = NormalizeAddressForCacheFileName(address);
    if (cache_root.empty() || normalized_address.empty()) {
        return {};
    }

    return cache_root + "/linux-direct-gatt-" + normalized_address + "-" + AddressTypeToken(address_type) + ".cache";
}

bool LoadCharacteristicCacheFile(const std::string& address, AddressType address_type,
                                 std::vector<Connection::CharacteristicHandle>* characteristics) {
    if (characteristics == nullptr) {
        return false;
    }

    const std::string cache_path = HandleCacheFilePath(address, address_type);
    if (cache_path.empty()) {
        return false;
    }

    std::ifstream input(cache_path);
    if (!input.is_open()) {
        return false;
    }

    std::string token;
    if (!(input >> token) || token != kHandleCacheMagic) {
        return false;
    }

    std::vector<Connection::CharacteristicHandle> loaded;
    while (input >> token) {
        if (token == "address") {
            std::string cached_address;
            if (!(input >> cached_address) ||
                NormalizeAddressForCacheFileName(cached_address) != NormalizeAddressForCacheFileName(address)) {
                return false;
            }
            continue;
        }

        if (token == "type") {
            std::string cached_address_type;
            if (!(input >> cached_address_type) || cached_address_type != AddressTypeToken(address_type)) {
                return false;
            }
            continue;
        }

        if (token != "char") {
            return false;
        }

        std::string service_uuid;
        std::string characteristic_uuid;
        std::string value_handle_text;
        std::string properties_text;
        if (!(input >> service_uuid >> characteristic_uuid >> value_handle_text >> properties_text)) {
            return false;
        }

        unsigned long value_handle = 0;
        unsigned long properties = 0;
        if (!ParseUnsignedText(value_handle_text, &value_handle) || !ParseUnsignedText(properties_text, &properties) ||
            value_handle == 0 || value_handle > kLastAttributeHandle || properties > 0xffu) {
            return false;
        }

        Connection::CharacteristicHandle characteristic;
        characteristic.service_uuid = service_uuid;
        characteristic.characteristic_uuid = characteristic_uuid;
        characteristic.value_handle = static_cast<uint16_t>(value_handle);
        characteristic.properties = static_cast<uint8_t>(properties);
        UpsertCharacteristic(&loaded, std::move(characteristic));
    }

    if (loaded.empty()) {
        return false;
    }

    *characteristics = std::move(loaded);
    return true;
}

void SaveCharacteristicCacheFile(const std::string& address, AddressType address_type,
                                 const std::vector<Connection::CharacteristicHandle>& characteristics) {
    const std::string cache_path = HandleCacheFilePath(address, address_type);
    if (cache_path.empty()) {
        return;
    }

    if (characteristics.empty()) {
        std::remove(cache_path.c_str());
        return;
    }

    const std::string cache_directory = ParentDirectory(cache_path);
    if (cache_directory.empty() || !EnsureDirectoryExists(cache_directory)) {
        return;
    }

    const std::string temporary_path = cache_path + ".tmp";
    {
        std::ofstream output(temporary_path, std::ios::trunc);
        if (!output.is_open()) {
            return;
        }

        output << kHandleCacheMagic << '\n';
        output << "address " << NormalizeAddressForCacheFileName(address) << '\n';
        output << "type " << AddressTypeToken(address_type) << '\n';
        for (const auto& characteristic : characteristics) {
            if (characteristic.value_handle == 0) {
                continue;
            }

            std::ostringstream line;
            line << "char " << characteristic.service_uuid << ' ' << characteristic.characteristic_uuid << " 0x"
                 << std::hex << std::nouppercase << characteristic.value_handle << " 0x"
                 << static_cast<unsigned int>(characteristic.properties);
            output << line.str() << '\n';
        }

        if (!output.good()) {
            std::remove(temporary_path.c_str());
            return;
        }
    }

    if (std::rename(temporary_path.c_str(), cache_path.c_str()) != 0) {
        std::remove(temporary_path.c_str());
    }
}

bdaddr_t ParseAddress(const std::string& address) {
    std::string hex;
    hex.reserve(12);
    for (unsigned char ch : address) {
        if (std::isxdigit(ch)) {
            hex.push_back(static_cast<char>(ch));
        }
    }
    if (hex.size() != 12) {
        throw Error("Invalid Bluetooth address: " + address);
    }

    uint8_t bytes[6] = {};
    for (size_t index = 0; index < 6; ++index) {
        bytes[index] = ParseHexByte(hex[index * 2], hex[index * 2 + 1]);
    }

    bdaddr_t result = {{0}};
    for (size_t index = 0; index < 6; ++index) {
        result.b[index] = bytes[5 - index];
    }
    return result;
}

int PollFd(int fd, short events, int timeout_ms) {
    pollfd pfd{};
    pfd.fd = fd;
    pfd.events = events;
    int result = 0;
    do {
        result = poll(&pfd, 1, timeout_ms);
    } while (result < 0 && errno == EINTR);
    if (result == 0) {
        throw Error("Timed out waiting for the Bluetooth socket.");
    }
    if (result < 0) {
        throw Error(std::string("poll() failed: ") + std::strerror(errno));
    }
    if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
        int socket_error = 0;
        socklen_t socket_error_size = sizeof(socket_error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &socket_error, &socket_error_size) == 0 && socket_error != 0) {
            throw BluetoothSocketError(socket_error);
        }
        throw Error("Bluetooth socket was closed.");
    }
    return result;
}

void SetBlockingMode(int fd, bool blocking) {
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        throw Error(std::string("fcntl(F_GETFL) failed: ") + std::strerror(errno));
    }
    const int new_flags = blocking ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK);
    if (fcntl(fd, F_SETFL, new_flags) < 0) {
        throw Error(std::string("fcntl(F_SETFL) failed: ") + std::strerror(errno));
    }
}

void ConnectSocketWithTimeout(int fd, const struct sockaddr_l2& remote, int timeout_ms) {
    SetBlockingMode(fd, false);
    int result = connect(fd, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote));
    if (result == 0) {
        SetBlockingMode(fd, true);
        return;
    }
    if (errno != EINPROGRESS) {
        throw Error(std::string("connect() failed: ") + std::strerror(errno));
    }

    try {
        PollFd(fd, POLLOUT, timeout_ms);
    } catch (const BluetoothSocketError& ex) {
        if (ex.error_code == ENOSYS) {
            throw LinkEstablishmentError();
        }
        throw;
    }
    int socket_error = 0;
    socklen_t socket_error_size = sizeof(socket_error);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &socket_error, &socket_error_size) < 0) {
        throw Error(std::string("getsockopt(SO_ERROR) failed: ") + std::strerror(errno));
    }
    if (socket_error != 0) {
        throw Error(std::string("connect() failed: ") + std::strerror(socket_error));
    }
    SetBlockingMode(fd, true);
}

uint8_t ToBluezAddressType(AddressType address_type) {
    return address_type == AddressType::Random ? BDADDR_LE_RANDOM : BDADDR_LE_PUBLIC;
}

int OpenLeAttSocket(const std::string& address, AddressType address_type, int timeout_ms) {
    const bdaddr_t remote_address = ParseAddress(address);
    int fd = socket(PF_BLUETOOTH, SOCK_SEQPACKET, BTPROTO_L2CAP);
    if (fd < 0) {
        throw Error(std::string("socket(PF_BLUETOOTH, SOCK_SEQPACKET, BTPROTO_L2CAP) failed: ") +
                    std::strerror(errno));
    }

    try {
        struct sockaddr_l2 local {};
        local.l2_family = AF_BLUETOOTH;
        local.l2_cid = htobs(kAttCid);
        local.l2_bdaddr_type = BDADDR_LE_PUBLIC;
        const bdaddr_t any_address = {{0, 0, 0, 0, 0, 0}};
        bacpy(&local.l2_bdaddr, &any_address);
        if (bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) < 0) {
            throw Error(std::string("bind(ATT CID) failed: ") + std::strerror(errno));
        }

        struct bt_security security {};
        security.level = BT_SECURITY_LOW;
        if (setsockopt(fd, SOL_BLUETOOTH, BT_SECURITY, &security, sizeof(security)) < 0) {
            throw Error(std::string("setsockopt(BT_SECURITY_LOW) failed: ") + std::strerror(errno));
        }

        struct sockaddr_l2 remote {};
        remote.l2_family = AF_BLUETOOTH;
        remote.l2_cid = htobs(kAttCid);
        remote.l2_bdaddr_type = ToBluezAddressType(address_type);
        bacpy(&remote.l2_bdaddr, &remote_address);
        ConnectSocketWithTimeout(fd, remote, timeout_ms);
        return fd;
    } catch (...) {
        close(fd);
        throw;
    }
}

class AttError : public Error {
  public:
    AttError(uint8_t request_opcode, uint16_t handle, uint8_t error_code)
        : Error(BuildMessage(request_opcode, handle, error_code)),
          request_opcode(request_opcode),
          handle(handle),
          error_code(error_code) {}

    uint8_t request_opcode;
    uint16_t handle;
    uint8_t error_code;

  private:
    static std::string BuildMessage(uint8_t request_opcode, uint16_t handle, uint8_t error_code) {
        std::ostringstream stream;
        stream << "ATT error response request_opcode=0x" << std::hex << static_cast<int>(request_opcode)
               << " handle=0x" << handle << " error=0x" << static_cast<int>(error_code);
        return stream.str();
    }
};

bool ShouldRefreshCharacteristicHandle(const AttError& error) {
    switch (error.request_opcode) {
        case kAttReadRequest:
        case kAttWriteRequest:
            return error.error_code == kAttErrorInvalidHandle || error.error_code == kAttErrorAttributeNotFound;
        case kAttReadBlobRequest:
            return error.error_code == kAttErrorInvalidHandle;
        default:
            return false;
    }
}

void SendPdu(int fd, const std::vector<uint8_t>& pdu, int timeout_ms) {
    PollFd(fd, POLLOUT, timeout_ms);
    ssize_t result = 0;
    do {
        result = write(fd, pdu.data(), pdu.size());
    } while (result < 0 && errno == EINTR);
    if (result < 0) {
        throw Error(std::string("ATT write() failed: ") + std::strerror(errno));
    }
    if (static_cast<size_t>(result) != pdu.size()) {
        throw Error("ATT write() sent a partial packet.");
    }
}

std::vector<uint8_t> ReceivePdu(int fd, uint16_t att_mtu, int timeout_ms) {
    PollFd(fd, POLLIN, timeout_ms);
    std::vector<uint8_t> pdu(std::max<uint16_t>(att_mtu, kDefaultAttMtu));
    ssize_t result = 0;
    do {
        result = read(fd, pdu.data(), pdu.size());
    } while (result < 0 && errno == EINTR);
    if (result < 0) {
        throw Error(std::string("ATT read() failed: ") + std::strerror(errno));
    }
    if (result == 0) {
        throw Error("ATT socket reached EOF.");
    }
    pdu.resize(static_cast<size_t>(result));
    return pdu;
}

using AttPduHandler = std::function<bool(const std::vector<uint8_t>& pdu, int timeout_ms)>;

std::vector<uint8_t> RequestResponse(int fd, uint16_t att_mtu, const std::vector<uint8_t>& request,
                                     uint8_t expected_opcode, int timeout_ms, AttPduHandler pdu_handler = {}) {
    SendPdu(fd, request, timeout_ms);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (true) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            throw Error("Timed out waiting for the ATT response.");
        }
        const int remaining_ms = static_cast<int>(std::max<int64_t>(
            1, std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count()));
        std::vector<uint8_t> response = ReceivePdu(fd, att_mtu, remaining_ms);
        if (response.empty()) {
            continue;
        }
        if (pdu_handler && pdu_handler(response, remaining_ms)) {
            continue;
        }
        if (response[0] == expected_opcode) {
            return response;
        }
        if (response[0] == kAttErrorResponse && response.size() >= 5) {
            throw AttError(response[1], ReadLe16(response.data() + 2), response[4]);
        }

        std::ostringstream stream;
        stream << "Unexpected ATT opcode 0x" << std::hex << static_cast<int>(response[0])
               << ", expected 0x" << static_cast<int>(expected_opcode) << ".";
        throw Error(stream.str());
    }
}

struct ServiceRange {
    uint16_t start_handle = 0;
    uint16_t end_handle = 0;
};

ServiceRange FindPrimaryService(int fd, uint16_t att_mtu, const std::string& service_uuid, int timeout_ms) {
    uint16_t start = kFirstAttributeHandle;
    while (start <= kLastAttributeHandle) {
        std::vector<uint8_t> request;
        request.reserve(7);
        request.push_back(kAttReadByGroupTypeRequest);
        AppendLe16(&request, start);
        AppendLe16(&request, kLastAttributeHandle);
        AppendLe16(&request, kPrimaryServiceUuid);

        std::vector<uint8_t> response;
        try {
            response = RequestResponse(fd, att_mtu, request, kAttReadByGroupTypeResponse, timeout_ms);
        } catch (const AttError& ex) {
            if (ex.request_opcode == kAttReadByGroupTypeRequest &&
                ex.error_code == kAttErrorAttributeNotFound) {
                break;
            }
            throw;
        }

        if (response.size() < 4) {
            throw Error("Malformed ATT Read By Group Type response.");
        }
        const uint8_t entry_length = response[1];
        if (entry_length != 6 && entry_length != 20) {
            throw Error("Unsupported service declaration length in ATT response.");
        }

        uint16_t last_end_handle = start;
        for (size_t offset = 2; offset + entry_length <= response.size(); offset += entry_length) {
            const uint16_t service_start = ReadLe16(response.data() + offset);
            const uint16_t service_end = ReadLe16(response.data() + offset + 2);
            last_end_handle = service_end;
            if (UuidMatches(response.data() + offset + 4, entry_length - 4, service_uuid)) {
                return ServiceRange{service_start, service_end};
            }
        }

        if (last_end_handle == kLastAttributeHandle || last_end_handle < start) {
            break;
        }
        start = static_cast<uint16_t>(last_end_handle + 1);
    }

    throw Error("GATT service was not found: " + service_uuid);
}

Connection::CharacteristicHandle FindCharacteristic(int fd, uint16_t att_mtu, const ServiceRange& service,
                                                    const std::string& service_uuid,
                                                    const std::string& characteristic_uuid, int timeout_ms) {
    uint16_t start = service.start_handle;
    while (start <= service.end_handle) {
        std::vector<uint8_t> request;
        request.reserve(7);
        request.push_back(kAttReadByTypeRequest);
        AppendLe16(&request, start);
        AppendLe16(&request, service.end_handle);
        AppendLe16(&request, kCharacteristicDeclarationUuid);

        std::vector<uint8_t> response;
        try {
            response = RequestResponse(fd, att_mtu, request, kAttReadByTypeResponse, timeout_ms);
        } catch (const AttError& ex) {
            if (ex.request_opcode == kAttReadByTypeRequest && ex.error_code == kAttErrorAttributeNotFound) {
                break;
            }
            throw;
        }

        if (response.size() < 9) {
            throw Error("Malformed ATT Read By Type response.");
        }
        const uint8_t entry_length = response[1];
        if (entry_length != 7 && entry_length != 21) {
            throw Error("Unsupported characteristic declaration length in ATT response.");
        }

        uint16_t last_declaration_handle = start;
        for (size_t offset = 2; offset + entry_length <= response.size(); offset += entry_length) {
            const uint16_t declaration_handle = ReadLe16(response.data() + offset);
            const uint8_t properties = response[offset + 2];
            const uint16_t value_handle = ReadLe16(response.data() + offset + 3);
            last_declaration_handle = declaration_handle;

            if (UuidMatches(response.data() + offset + 5, entry_length - 5, characteristic_uuid)) {
                Connection::CharacteristicHandle characteristic;
                characteristic.service_uuid = service_uuid;
                characteristic.characteristic_uuid =
                    UuidFromAttBytes(response.data() + offset + 5, entry_length - 5);
                if (characteristic.characteristic_uuid.empty()) {
                    characteristic.characteristic_uuid = characteristic_uuid;
                }
                characteristic.value_handle = value_handle;
                characteristic.properties = properties;
                return characteristic;
            }
        }

        if (last_declaration_handle == kLastAttributeHandle || last_declaration_handle < start) {
            break;
        }
        start = static_cast<uint16_t>(last_declaration_handle + 1);
    }

    throw Error("GATT characteristic was not found: " + characteristic_uuid);
}

uint16_t FindCharacteristicDescriptorEnd(int fd, uint16_t att_mtu, const ServiceRange& service,
                                         const Connection::CharacteristicHandle& characteristic, int timeout_ms) {
    if (characteristic.value_handle == 0 || characteristic.value_handle == kLastAttributeHandle) {
        throw Error("The notification characteristic has no descriptor range.");
    }

    uint16_t start = static_cast<uint16_t>(characteristic.value_handle + 1);
    while (start <= service.end_handle) {
        std::vector<uint8_t> request;
        request.reserve(7);
        request.push_back(kAttReadByTypeRequest);
        AppendLe16(&request, start);
        AppendLe16(&request, service.end_handle);
        AppendLe16(&request, kCharacteristicDeclarationUuid);

        std::vector<uint8_t> response;
        try {
            response = RequestResponse(fd, att_mtu, request, kAttReadByTypeResponse, timeout_ms);
        } catch (const AttError& ex) {
            if (ex.request_opcode == kAttReadByTypeRequest && ex.error_code == kAttErrorAttributeNotFound) {
                return service.end_handle;
            }
            throw;
        }

        if (response.size() < 9 || (response[1] != 7 && response[1] != 21) ||
            (response.size() - 2) % response[1] != 0) {
            throw Error("Malformed ATT characteristic declaration response.");
        }

        const uint16_t next_declaration_handle = ReadLe16(response.data() + 2);
        if (next_declaration_handle <= characteristic.value_handle || next_declaration_handle > service.end_handle) {
            throw Error("ATT returned an invalid next characteristic declaration handle.");
        }
        return static_cast<uint16_t>(next_declaration_handle - 1);
    }

    return service.end_handle;
}

uint16_t FindClientCharacteristicConfigurationDescriptor(int fd, uint16_t att_mtu, const ServiceRange& service,
                                                         const Connection::CharacteristicHandle& characteristic,
                                                         int timeout_ms) {
    if (characteristic.value_handle == 0 || characteristic.value_handle == kLastAttributeHandle) {
        throw Error("The notification characteristic has no descriptor range.");
    }

    const uint16_t descriptor_end = FindCharacteristicDescriptorEnd(fd, att_mtu, service, characteristic, timeout_ms);
    if (descriptor_end <= characteristic.value_handle) {
        throw Error("The notification characteristic does not expose a CCCD descriptor.");
    }

    uint16_t start = static_cast<uint16_t>(characteristic.value_handle + 1);
    while (start <= descriptor_end) {
        std::vector<uint8_t> request;
        request.reserve(5);
        request.push_back(kAttFindInformationRequest);
        AppendLe16(&request, start);
        AppendLe16(&request, descriptor_end);

        std::vector<uint8_t> response;
        try {
            response = RequestResponse(fd, att_mtu, request, kAttFindInformationResponse, timeout_ms);
        } catch (const AttError& ex) {
            if (ex.request_opcode == kAttFindInformationRequest &&
                ex.error_code == kAttErrorAttributeNotFound) {
                break;
            }
            throw;
        }

        if (response.size() < 2) {
            throw Error("Malformed ATT Find Information response.");
        }

        const uint8_t format = response[1];
        const size_t entry_size = format == 0x01 ? 4 : (format == 0x02 ? 18 : 0);
        if (entry_size == 0 || (response.size() - 2) == 0 || (response.size() - 2) % entry_size != 0) {
            throw Error("Malformed ATT Find Information entry.");
        }

        uint16_t last_handle = 0;
        for (size_t offset = 2; offset < response.size(); offset += entry_size) {
            const uint16_t handle = ReadLe16(response.data() + offset);
            if (handle < start || handle > descriptor_end || (last_handle != 0 && handle <= last_handle)) {
                throw Error("ATT Find Information returned invalid descriptor handles.");
            }
            last_handle = handle;

            const uint8_t* uuid = response.data() + offset + 2;
            const size_t uuid_size = entry_size - 2;
            if ((uuid_size == 2 && ReadLe16(uuid) == kClientCharacteristicConfigurationUuid) ||
                (uuid_size == 16 && UuidMatches(uuid, uuid_size, kClientCharacteristicConfigurationUuidString))) {
                return handle;
            }
        }

        if (last_handle == 0 || last_handle == kLastAttributeHandle || last_handle >= descriptor_end) {
            break;
        }
        start = static_cast<uint16_t>(last_handle + 1);
    }

    throw Error("The notification characteristic does not expose a CCCD descriptor.");
}

}  // namespace

const char* AddressTypeName(AddressType address_type) noexcept {
    return address_type == AddressType::Random ? "random" : "public";
}

Connection::~Connection() {
    disconnect();
}

Connection::Connection(Connection&& other) noexcept {
    *this = std::move(other);
}

Connection& Connection::operator=(Connection&& other) noexcept {
    if (this == &other) {
        return *this;
    }

    disconnect();
    fd_ = other.fd_;
    att_mtu_ = other.att_mtu_;
    address_ = std::move(other.address_);
    address_type_ = other.address_type_;
    characteristics_ = std::move(other.characteristics_);
    subscriptions_ = std::move(other.subscriptions_);
    pending_notifications_ = std::move(other.pending_notifications_);

    other.fd_ = -1;
    other.att_mtu_ = kDefaultAttMtu;
    other.address_type_ = AddressType::Public;
    other.subscriptions_.clear();
    other.pending_notifications_.clear();
    return *this;
}

void Connection::connect(const std::string& address, const std::vector<AddressType>& address_types, int timeout_ms) {
    disconnect();

    std::string last_error;
    const std::vector<AddressType> candidates =
        address_types.empty() ? std::vector<AddressType>{AddressType::Public, AddressType::Random} : address_types;

    for (AddressType address_type : candidates) {
        for (int attempt = 0; attempt < kLinkFailureMaxAttempts; ++attempt) {
            try {
                fd_ = OpenLeAttSocket(address, address_type, timeout_ms);
                address_ = address;
                address_type_ = address_type;
                att_mtu_ = kDefaultAttMtu;
                characteristics_.clear();
                load_cached_characteristics();
                exchange_mtu(timeout_ms);
                discover_protocol_characteristic(timeout_ms);
                save_cached_characteristics();
                return;
            } catch (const LinkEstablishmentError& ex) {
                last_error = std::string(AddressTypeName(address_type)) + ": " + ex.what() +
                             " attempt=" + std::to_string(attempt + 1) + "/" +
                             std::to_string(kLinkFailureMaxAttempts);
                disconnect();
                if (attempt + 1 < kLinkFailureMaxAttempts) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(kLinkFailureRetryDelayMs));
                    continue;
                }
            } catch (const std::exception& ex) {
                last_error = std::string(AddressTypeName(address_type)) + ": " + ex.what();
                disconnect();
            }
            break;
        }
    }

    throw Error(last_error.empty() ? "LE ATT direct connection failed." : last_error);
}

void Connection::disconnect() noexcept {
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
    att_mtu_ = kDefaultAttMtu;
    address_.clear();
    address_type_ = AddressType::Public;
    characteristics_.clear();
    subscriptions_.clear();
    pending_notifications_.clear();
}

bool Connection::is_connected() const noexcept {
    return fd_ >= 0;
}

uint16_t Connection::att_mtu() const noexcept {
    return att_mtu_;
}

uint16_t Connection::payload_mtu() const noexcept {
    return att_mtu_ > 3 ? static_cast<uint16_t>(att_mtu_ - 3) : 0;
}

const std::string& Connection::address() const noexcept {
    return address_;
}

AddressType Connection::address_type() const noexcept {
    return address_type_;
}

std::vector<CharacteristicInfo> Connection::characteristics() const {
    std::vector<CharacteristicInfo> result;
    result.reserve(characteristics_.size());
    for (const auto& characteristic : characteristics_) {
        result.push_back(CharacteristicInfo{characteristic.service_uuid, characteristic.characteristic_uuid,
                                            characteristic.properties});
    }
    return result;
}

void Connection::exchange_mtu(int timeout_ms) {
    std::vector<uint8_t> request;
    request.reserve(3);
    request.push_back(kAttExchangeMtuRequest);
    AppendLe16(&request, kRequestedAttMtu);

    try {
        const std::vector<uint8_t> response =
            RequestResponse(fd_, att_mtu_, request, kAttExchangeMtuResponse, timeout_ms);
        if (response.size() >= 3) {
            const uint16_t server_mtu = ReadLe16(response.data() + 1);
            att_mtu_ = std::max<uint16_t>(kDefaultAttMtu, std::min<uint16_t>(kRequestedAttMtu, server_mtu));
        }
    } catch (const AttError&) {
        att_mtu_ = kDefaultAttMtu;
    }
}

void Connection::load_cached_characteristics() {
    std::vector<CharacteristicHandle> cached_characteristics;
    if (LoadCharacteristicCacheFile(address_, address_type_, &cached_characteristics)) {
        characteristics_ = std::move(cached_characteristics);
    }
}

void Connection::save_cached_characteristics() const noexcept {
    try {
        SaveCharacteristicCacheFile(address_, address_type_, characteristics_);
    } catch (...) {
    }
}

void Connection::discover_protocol_characteristic(int timeout_ms) {
    const CharacteristicHandle* characteristic =
        &find_or_discover_characteristic(kProtocolServiceUuid, kProtocolCharacteristicUuid, timeout_ms);
    if ((characteristic->properties & kPropertyRead) == 0 ||
        (characteristic->properties & (kPropertyWrite | kPropertyWriteWithoutResponse)) == 0) {
        characteristic = &rediscover_characteristic(kProtocolServiceUuid, kProtocolCharacteristicUuid, timeout_ms);
    }
    if ((characteristic->properties & kPropertyRead) == 0) {
        throw Error("The protocol characteristic does not support ATT read.");
    }
    if ((characteristic->properties & (kPropertyWrite | kPropertyWriteWithoutResponse)) == 0) {
        throw Error("The protocol characteristic does not support ATT write.");
    }
}

void Connection::discover_characteristic(const std::string& service_uuid, const std::string& characteristic_uuid,
                                         int timeout_ms) {
    const std::string normalized_service = NormalizeUuid(service_uuid);
    const std::string normalized_characteristic = NormalizeUuid(characteristic_uuid);
    for (const auto& characteristic : characteristics_) {
        if (NormalizeUuid(characteristic.service_uuid) == normalized_service &&
            NormalizeUuid(characteristic.characteristic_uuid) == normalized_characteristic) {
            return;
        }
    }

    const ServiceRange service = FindPrimaryService(fd_, att_mtu_, service_uuid, timeout_ms);
    UpsertCharacteristic(&characteristics_,
                         FindCharacteristic(fd_, att_mtu_, service, service_uuid, characteristic_uuid, timeout_ms));
    save_cached_characteristics();
}

const Connection::CharacteristicHandle& Connection::rediscover_characteristic(const std::string& service_uuid,
                                                                              const std::string& characteristic_uuid,
                                                                              int timeout_ms) {
    characteristics_.erase(
        std::remove_if(characteristics_.begin(), characteristics_.end(),
                       [&service_uuid, &characteristic_uuid](const CharacteristicHandle& characteristic) {
                           return MatchesCharacteristic(characteristic, service_uuid, characteristic_uuid);
                       }),
        characteristics_.end());
    save_cached_characteristics();
    discover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
    return find_characteristic(service_uuid, characteristic_uuid);
}

const Connection::CharacteristicHandle& Connection::find_characteristic(
    const std::string& service_uuid, const std::string& characteristic_uuid) const {
    const std::string normalized_service = NormalizeUuid(service_uuid);
    const std::string normalized_characteristic = NormalizeUuid(characteristic_uuid);
    for (const auto& characteristic : characteristics_) {
        if (NormalizeUuid(characteristic.service_uuid) == normalized_service &&
            NormalizeUuid(characteristic.characteristic_uuid) == normalized_characteristic) {
            return characteristic;
        }
    }

    throw Error("Direct ATT connection does not have the requested characteristic.");
}

const Connection::CharacteristicHandle& Connection::find_or_discover_characteristic(
    const std::string& service_uuid, const std::string& characteristic_uuid, int timeout_ms) {
    const std::string normalized_service = NormalizeUuid(service_uuid);
    const std::string normalized_characteristic = NormalizeUuid(characteristic_uuid);
    for (const auto& characteristic : characteristics_) {
        if (NormalizeUuid(characteristic.service_uuid) == normalized_service &&
            NormalizeUuid(characteristic.characteristic_uuid) == normalized_characteristic) {
            return characteristic;
        }
    }

    discover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
    return find_characteristic(service_uuid, characteristic_uuid);
}

bool Connection::dispatch_notification(const std::vector<uint8_t>& pdu, int timeout_ms) {
    if (pdu.empty() ||
        (pdu[0] != kAttHandleValueNotification && pdu[0] != kAttHandleValueIndication)) {
        return false;
    }
    if (pdu.size() < 3) {
        throw Error("Malformed ATT Handle Value notification.");
    }

    const uint16_t value_handle = ReadLe16(pdu.data() + 1);
    if (pdu[0] == kAttHandleValueIndication) {
        SendPdu(fd_, std::vector<uint8_t>{kAttHandleValueConfirmation}, timeout_ms);
    }

    const auto subscription = std::find_if(
        subscriptions_.begin(), subscriptions_.end(), [value_handle](const Subscription& item) {
            return item.value_handle == value_handle;
        });
    if (subscription != subscriptions_.end()) {
        PendingNotification notification;
        notification.value_handle = value_handle;
        notification.payload.assign(pdu.begin() + 3, pdu.end());
        pending_notifications_.push_back(std::move(notification));
    }
    return true;
}

bool Connection::take_pending_notification(uint16_t value_handle, std::vector<uint8_t>* payload) {
    if (payload == nullptr) {
        return false;
    }

    const auto notification = std::find_if(
        pending_notifications_.begin(), pending_notifications_.end(), [value_handle](const PendingNotification& item) {
            return item.value_handle == value_handle;
        });
    if (notification == pending_notifications_.end()) {
        return false;
    }

    *payload = std::move(notification->payload);
    pending_notifications_.erase(notification);
    return true;
}

void Connection::discard_pending_notifications(uint16_t value_handle) {
    pending_notifications_.erase(
        std::remove_if(pending_notifications_.begin(), pending_notifications_.end(),
                       [value_handle](const PendingNotification& item) { return item.value_handle == value_handle; }),
        pending_notifications_.end());
}

std::vector<uint8_t> Connection::read(const std::string& service_uuid, const std::string& characteristic_uuid,
                                      int timeout_ms) {
    if (fd_ < 0) {
        throw Error("Direct ATT connection is not open.");
    }

    auto perform_read_once = [&]() {
        const CharacteristicHandle* characteristic =
            &find_or_discover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
        if ((characteristic->properties & kPropertyRead) == 0) {
            characteristic = &rediscover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
            if ((characteristic->properties & kPropertyRead) == 0) {
                throw Error("GATT characteristic does not support ATT read.");
            }
        }

        std::vector<uint8_t> request;
        request.reserve(3);
        request.push_back(kAttReadRequest);
        AppendLe16(&request, characteristic->value_handle);
        const auto handler = [this](const std::vector<uint8_t>& pdu, int pdu_timeout_ms) {
            return dispatch_notification(pdu, pdu_timeout_ms);
        };
        std::vector<uint8_t> response =
            RequestResponse(fd_, att_mtu_, request, kAttReadResponse, timeout_ms, handler);
        std::vector<uint8_t> value(response.begin() + 1, response.end());

        while (value.size() == static_cast<size_t>(std::max<int>(1, att_mtu_ - 1))) {
            std::vector<uint8_t> blob_request;
            blob_request.reserve(5);
            blob_request.push_back(kAttReadBlobRequest);
            AppendLe16(&blob_request, characteristic->value_handle);
            AppendLe16(&blob_request, static_cast<uint16_t>(value.size()));

            try {
                response = RequestResponse(fd_, att_mtu_, blob_request, kAttReadBlobResponse, timeout_ms, handler);
            } catch (const AttError& ex) {
                if (ex.request_opcode == kAttReadBlobRequest &&
                    (ex.error_code == kAttErrorAttributeNotFound || ex.error_code == kAttErrorAttributeNotLong)) {
                    break;
                }
                throw;
            }
            const size_t previous_size = value.size();
            value.insert(value.end(), response.begin() + 1, response.end());
            if (value.size() == previous_size || response.size() < att_mtu_) {
                break;
            }
        }

        return value;
    };

    try {
        return perform_read_once();
    } catch (const AttError& ex) {
        if (!ShouldRefreshCharacteristicHandle(ex)) {
            throw;
        }
    }

    (void)rediscover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
    return perform_read_once();
}

void Connection::write_request(const std::string& service_uuid, const std::string& characteristic_uuid,
                               const uint8_t* data, size_t data_size, int timeout_ms) {
    if (fd_ < 0) {
        throw Error("Direct ATT connection is not open.");
    }
    if (data == nullptr && data_size != 0) {
        throw Error("ATT write payload is null.");
    }

    auto perform_write_once = [&]() {
        const CharacteristicHandle* characteristic =
            &find_or_discover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
        if ((characteristic->properties & kPropertyWrite) == 0) {
            characteristic = &rediscover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
            if ((characteristic->properties & kPropertyWrite) == 0) {
                throw Error("GATT characteristic does not support ATT Write Request.");
            }
        }
        if (data_size > payload_mtu()) {
            throw Error("ATT Write Request payload is larger than the negotiated MTU.");
        }

        std::vector<uint8_t> request;
        request.reserve(3 + data_size);
        request.push_back(kAttWriteRequest);
        AppendLe16(&request, characteristic->value_handle);
        if (data_size != 0) {
            request.insert(request.end(), data, data + data_size);
        }
        const auto handler = [this](const std::vector<uint8_t>& pdu, int pdu_timeout_ms) {
            return dispatch_notification(pdu, pdu_timeout_ms);
        };
        (void)RequestResponse(fd_, att_mtu_, request, kAttWriteResponse, timeout_ms, handler);
    };

    try {
        perform_write_once();
        return;
    } catch (const AttError& ex) {
        if (!ShouldRefreshCharacteristicHandle(ex)) {
            throw;
        }
    }

    (void)rediscover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
    perform_write_once();
}

void Connection::write_command(const std::string& service_uuid, const std::string& characteristic_uuid,
                               const uint8_t* data, size_t data_size, int timeout_ms) {
    if (fd_ < 0) {
        throw Error("Direct ATT connection is not open.");
    }
    if (data == nullptr && data_size != 0) {
        throw Error("ATT write payload is null.");
    }

    const CharacteristicHandle* characteristic =
        &find_or_discover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
    if ((characteristic->properties & kPropertyWriteWithoutResponse) == 0) {
        characteristic = &rediscover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
        if ((characteristic->properties & kPropertyWriteWithoutResponse) == 0) {
            throw Error("GATT characteristic does not support ATT Write Command.");
        }
    }
    if (data_size > payload_mtu()) {
        throw Error("ATT Write Command payload is larger than the negotiated MTU.");
    }

    std::vector<uint8_t> request;
    request.reserve(3 + data_size);
    request.push_back(kAttWriteCommand);
    AppendLe16(&request, characteristic->value_handle);
    if (data_size != 0) {
        request.insert(request.end(), data, data + data_size);
    }
    SendPdu(fd_, request, timeout_ms);
}

void Connection::subscribe(const std::string& service_uuid, const std::string& characteristic_uuid, int timeout_ms) {
    if (fd_ < 0) {
        throw Error("Direct ATT connection is not open.");
    }
    if (timeout_ms <= 0) {
        throw Error("ATT notification subscription timeout must be positive.");
    }

    const auto existing = std::find_if(
        subscriptions_.begin(), subscriptions_.end(), [&service_uuid, &characteristic_uuid](const Subscription& item) {
            return NormalizeUuid(item.service_uuid) == NormalizeUuid(service_uuid) &&
                   NormalizeUuid(item.characteristic_uuid) == NormalizeUuid(characteristic_uuid);
        });
    if (existing != subscriptions_.end()) {
        throw Error("ATT notification characteristic is already subscribed.");
    }

    auto subscribe_once = [this, &service_uuid, &characteristic_uuid, timeout_ms](
                              const CharacteristicHandle& characteristic) {
        uint16_t cccd_value = 0;
        if ((characteristic.properties & kPropertyNotify) != 0) {
            cccd_value = 0x0001;
        } else if ((characteristic.properties & kPropertyIndicate) != 0) {
            cccd_value = 0x0002;
        } else {
            throw Error("GATT characteristic does not support ATT Notify or Indicate.");
        }

        const ServiceRange service = FindPrimaryService(fd_, att_mtu_, service_uuid, timeout_ms);
        const uint16_t cccd_handle =
            FindClientCharacteristicConfigurationDescriptor(fd_, att_mtu_, service, characteristic, timeout_ms);

        Subscription subscription;
        subscription.service_uuid = service_uuid;
        subscription.characteristic_uuid = characteristic_uuid;
        subscription.value_handle = characteristic.value_handle;
        subscription.cccd_handle = cccd_handle;
        discard_pending_notifications(subscription.value_handle);
        subscriptions_.push_back(subscription);

        try {
            std::vector<uint8_t> request;
            request.reserve(5);
            request.push_back(kAttWriteRequest);
            AppendLe16(&request, cccd_handle);
            AppendLe16(&request, cccd_value);
            const auto handler = [this](const std::vector<uint8_t>& pdu, int pdu_timeout_ms) {
                return dispatch_notification(pdu, pdu_timeout_ms);
            };
            (void)RequestResponse(fd_, att_mtu_, request, kAttWriteResponse, timeout_ms, handler);
        } catch (...) {
            discard_pending_notifications(subscription.value_handle);
            subscriptions_.pop_back();
            throw;
        }
    };

    const CharacteristicHandle* characteristic =
        &find_or_discover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
    if ((characteristic->properties & (kPropertyNotify | kPropertyIndicate)) == 0) {
        characteristic = &rediscover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
    }

    try {
        subscribe_once(*characteristic);
    } catch (const AttError& ex) {
        if (!ShouldRefreshCharacteristicHandle(ex)) {
            throw;
        }
        characteristic = &rediscover_characteristic(service_uuid, characteristic_uuid, timeout_ms);
        subscribe_once(*characteristic);
    }
}

std::vector<uint8_t> Connection::wait_for_notification(const std::string& service_uuid,
                                                        const std::string& characteristic_uuid, int timeout_ms) {
    if (fd_ < 0) {
        throw Error("Direct ATT connection is not open.");
    }
    if (timeout_ms <= 0) {
        throw Error("ATT notification wait timeout must be positive.");
    }

    const auto subscription = std::find_if(
        subscriptions_.begin(), subscriptions_.end(), [&service_uuid, &characteristic_uuid](const Subscription& item) {
            return NormalizeUuid(item.service_uuid) == NormalizeUuid(service_uuid) &&
                   NormalizeUuid(item.characteristic_uuid) == NormalizeUuid(characteristic_uuid);
        });
    if (subscription == subscriptions_.end()) {
        throw Error("ATT notification characteristic is not subscribed.");
    }

    const uint16_t value_handle = subscription->value_handle;
    std::vector<uint8_t> payload;
    if (take_pending_notification(value_handle, &payload)) {
        return payload;
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (true) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            throw Error("Timed out waiting for an ATT notification.");
        }
        const int remaining_ms = static_cast<int>(std::max<int64_t>(
            1, std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count()));
        const std::vector<uint8_t> pdu = ReceivePdu(fd_, att_mtu_, remaining_ms);
        if (dispatch_notification(pdu, remaining_ms)) {
            if (take_pending_notification(value_handle, &payload)) {
                return payload;
            }
            continue;
        }

        std::ostringstream stream;
        stream << "Unexpected ATT opcode 0x" << std::hex << static_cast<int>(pdu.empty() ? 0 : pdu[0])
               << " while waiting for a notification.";
        throw Error(stream.str());
    }
}

void Connection::unsubscribe(const std::string& service_uuid, const std::string& characteristic_uuid, int timeout_ms) {
    if (fd_ < 0) {
        throw Error("Direct ATT connection is not open.");
    }
    if (timeout_ms <= 0) {
        throw Error("ATT notification unsubscription timeout must be positive.");
    }

    const auto subscription = std::find_if(
        subscriptions_.begin(), subscriptions_.end(), [&service_uuid, &characteristic_uuid](const Subscription& item) {
            return NormalizeUuid(item.service_uuid) == NormalizeUuid(service_uuid) &&
                   NormalizeUuid(item.characteristic_uuid) == NormalizeUuid(characteristic_uuid);
        });
    if (subscription == subscriptions_.end()) {
        return;
    }

    const Subscription item = *subscription;
    try {
        std::vector<uint8_t> request;
        request.reserve(5);
        request.push_back(kAttWriteRequest);
        AppendLe16(&request, item.cccd_handle);
        AppendLe16(&request, 0x0000);
        const auto handler = [this](const std::vector<uint8_t>& pdu, int pdu_timeout_ms) {
            return dispatch_notification(pdu, pdu_timeout_ms);
        };
        (void)RequestResponse(fd_, att_mtu_, request, kAttWriteResponse, timeout_ms, handler);
    } catch (...) {
        discard_pending_notifications(item.value_handle);
        subscriptions_.erase(subscription);
        throw;
    }

    discard_pending_notifications(item.value_handle);
    subscriptions_.erase(subscription);
}

}  // namespace LinuxDirect
}  // namespace OrbBle
