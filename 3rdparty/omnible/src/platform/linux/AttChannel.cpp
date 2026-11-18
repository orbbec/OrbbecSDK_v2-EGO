#include "platform/linux/AttChannel.h"

#include "platform/linux/LinuxSupport.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <poll.h>
#include <sstream>
#include <sys/stat.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

#include <bluetooth/bluetooth.h>
#include <bluetooth/l2cap.h>

namespace omnible { namespace ble {
namespace {

const std::uint16_t kAttCid = 4;
const std::uint16_t kDefaultAttMtu = 23;
// The reference direct-GATT path requests 128, not 512. The provisioning
// characteristic exchange is a handful of short frames, so a larger MTU buys
// nothing while a peer that rejects it would fall back to the 23-byte default.
const std::uint16_t kRequestedAttMtu = 128;
const std::uint16_t kFirstHandle = 0x0001;
const std::uint16_t kLastHandle = 0xffff;
const std::uint16_t kPrimaryServiceUuid = 0x2800;
const std::uint16_t kCharacteristicUuid = 0x2803;

const std::uint8_t kPropertyRead = 0x02;
const std::uint8_t kPropertyWriteCommand = 0x04;
const std::uint8_t kPropertyWriteRequest = 0x08;
const std::uint8_t kPropertyNotify = 0x10;
const std::uint8_t kPropertyIndicate = 0x20;

const std::uint8_t kAttErrorResponse = 0x01;
const std::uint8_t kAttExchangeMtuRequest = 0x02;
const std::uint8_t kAttExchangeMtuResponse = 0x03;
const std::uint8_t kAttFindInformationRequest = 0x04;
const std::uint8_t kAttFindInformationResponse = 0x05;
const std::uint8_t kAttReadByTypeRequest = 0x08;
const std::uint8_t kAttReadByTypeResponse = 0x09;
const std::uint8_t kAttReadRequest = 0x0a;
const std::uint8_t kAttReadResponse = 0x0b;
const std::uint8_t kAttReadBlobRequest = 0x0c;
const std::uint8_t kAttReadBlobResponse = 0x0d;
const std::uint8_t kAttReadByGroupTypeRequest = 0x10;
const std::uint8_t kAttReadByGroupTypeResponse = 0x11;
const std::uint8_t kAttWriteRequest = 0x12;
const std::uint8_t kAttWriteResponse = 0x13;
const std::uint8_t kAttHandleValueNotification = 0x1b;
const std::uint8_t kAttHandleValueIndication = 0x1d;
const std::uint8_t kAttHandleValueConfirmation = 0x1e;
const std::uint8_t kAttWriteCommand = 0x52;

const std::uint8_t kAttErrorInvalidHandle = 0x01;
const std::uint8_t kAttErrorAttributeNotFound = 0x0a;

// Disk handle-cache format shared with the reference implementation, so a
// device provisioned by either backend reuses the same cached handle table.
const char kHandleCacheMagic[] = "OMNIBLE_LINUX_DIRECT_GATT_CACHE_V1";
const char kProtocolServiceUuid[] = "0000ffe0-0000-1000-8000-00805f9b34fb";
const char kProtocolCharacteristicUuid[] = "0000ff03-0000-1000-8000-00805f9b34fb";

void AppendLe16(std::vector<std::uint8_t>* output, std::uint16_t value) {
    output->push_back(static_cast<std::uint8_t>(value & 0xffu));
    output->push_back(static_cast<std::uint8_t>((value >> 8) & 0xffu));
}

int HexNibble(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return 10 + ch - 'a';
    if (ch >= 'A' && ch <= 'F') return 10 + ch - 'A';
    return -1;
}

std::string UuidFromAtt(const std::uint8_t* data, std::size_t size) {
    if (size == 2) return linux_support::Uuid16ToString(linux_support::ReadLe16(data));
    if (size != 16) return std::string();
    static const char kDigits[] = "0123456789abcdef";
    std::string uuid;
    uuid.reserve(36);
    for (std::size_t index = 0; index < 16; ++index) {
        if (index == 4 || index == 6 || index == 8 || index == 10) uuid.push_back('-');
        const std::uint8_t byte = data[15 - index];
        uuid.push_back(kDigits[(byte >> 4) & 0x0f]);
        uuid.push_back(kDigits[byte & 0x0f]);
    }
    return uuid;
}

bool UuidMatches(const std::uint8_t* data, std::size_t size, const std::string& expected) {
    if (size != 2 && size != 16) return false;
    std::uint16_t expected16 = 0;
    if (linux_support::UuidTo16(expected, &expected16)) {
        if (size == 2) return linux_support::ReadLe16(data) == expected16;

        static const std::uint8_t kBase[16] = {
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
            0x80, 0x00, 0x00, 0x80, 0x5f, 0x9b, 0x34, 0xfb,
        };
        std::uint8_t expected_bytes[16];
        std::memcpy(expected_bytes, kBase, sizeof(expected_bytes));
        expected_bytes[2] = static_cast<std::uint8_t>((expected16 >> 8) & 0xffu);
        expected_bytes[3] = static_cast<std::uint8_t>(expected16 & 0xffu);
        for (std::size_t index = 0; index < 16; ++index) {
            if (data[index] != expected_bytes[15 - index]) return false;
        }
        return true;
    }

    if (size == 2) return false;
    const std::string normalized = linux_support::NormalizeUuid(expected);
    if (normalized.size() != 32) return false;
    std::uint8_t expected_bytes[16];
    for (std::size_t index = 0; index < 16; ++index) {
        const int high = HexNibble(normalized[index * 2]);
        const int low = HexNibble(normalized[index * 2 + 1]);
        if (high < 0 || low < 0) return false;
        expected_bytes[index] = static_cast<std::uint8_t>((high << 4) | low);
    }
    // `expected` is display order; a 128-bit ATT UUID arrives little-endian, so
    // each wire byte holds the mirrored position of the display bytes.
    for (std::size_t index = 0; index < 16; ++index) {
        if (data[index] != expected_bytes[15 - index]) return false;
    }
    return true;
}

class AttProtocolError : public AttChannelError {
public:
    AttProtocolError(std::uint8_t opcode, std::uint16_t handle, std::uint8_t code)
        : AttChannelError(ErrorCode::OperationFailed, Build(opcode, handle, code)),
          opcode_(opcode), code_(code) {}
    std::uint8_t opcode() const noexcept { return opcode_; }
    std::uint8_t code() const noexcept { return code_; }
private:
    static std::string Build(std::uint8_t opcode, std::uint16_t handle, std::uint8_t code) {
        std::ostringstream stream;
        stream << "ATT error response request=0x" << std::hex << static_cast<int>(opcode)
               << " handle=0x" << handle << " error=0x" << static_cast<int>(code);
        return stream.str();
    }
    std::uint8_t opcode_;
    std::uint8_t code_;
};

bool ShouldRediscover(const AttProtocolError& error) {
    switch (error.opcode()) {
        case kAttReadRequest:
        case kAttWriteRequest:
            return error.code() == kAttErrorInvalidHandle || error.code() == kAttErrorAttributeNotFound;
        default:
            return false;
    }
}

std::string NormalizeAddressForCacheFileName(const std::string& address) {
    std::string normalized;
    normalized.reserve(address.size());
    for (std::size_t index = 0; index < address.size(); ++index) {
        const unsigned char ch = static_cast<unsigned char>(address[index]);
        if (std::isxdigit(ch)) normalized.push_back(static_cast<char>(std::toupper(ch)));
    }
    return normalized;
}

const char* AddressTypeToken(AttAddressType type) noexcept {
    return type == AttAddressType::Random ? "random" : "public";
}

bool IsFalseLikeEnvValue(const char* value) {
    if (value == nullptr) return false;
    std::string normalized;
    for (const char* cursor = value; *cursor != '\0'; ++cursor) {
        const unsigned char ch = static_cast<unsigned char>(*cursor);
        if (ch != '-') normalized.push_back(static_cast<char>(std::tolower(ch)));
    }
    return normalized == "0" || normalized == "false" || normalized == "off" || normalized == "no" ||
           normalized == "disable" || normalized == "disabled";
}

bool ParseUnsignedText(const std::string& text, unsigned long* value) {
    if (value == nullptr || text.empty()) return false;
    char* end = nullptr;
    errno = 0;
    const unsigned long parsed = std::strtoul(text.c_str(), &end, 0);
    if (errno == ERANGE || end == text.c_str() || (end != nullptr && *end != '\0')) return false;
    *value = parsed;
    return true;
}

std::string ParentDirectory(const std::string& path) {
    const std::size_t last_separator = path.find_last_of('/');
    if (last_separator == std::string::npos) return std::string();
    if (last_separator == 0) return "/";
    return path.substr(0, last_separator);
}

bool EnsureDirectoryExists(const std::string& path) {
    if (path.empty()) return false;
    struct stat info;
    std::memset(&info, 0, sizeof(info));
    if (::stat(path.c_str(), &info) == 0) return S_ISDIR(info.st_mode);
    const std::string parent = ParentDirectory(path);
    if (!parent.empty() && parent != path && !EnsureDirectoryExists(parent)) return false;
    if (::mkdir(path.c_str(), 0700) == 0) return true;
    if (errno != EEXIST) return false;
    if (::stat(path.c_str(), &info) == 0) return S_ISDIR(info.st_mode);
    return false;
}

std::string ResolveHandleCacheRootDirectory() {
    const char* cache_enabled = std::getenv("OMNIBLE_LINUX_HANDLE_CACHE");
    if (cache_enabled != nullptr && IsFalseLikeEnvValue(cache_enabled)) return std::string();
    const char* override_directory = std::getenv("OMNIBLE_LINUX_HANDLE_CACHE_DIR");
    if (override_directory != nullptr && override_directory[0] != '\0') return override_directory;
    const char* xdg_cache_home = std::getenv("XDG_CACHE_HOME");
    if (xdg_cache_home != nullptr && xdg_cache_home[0] != '\0') return std::string(xdg_cache_home) + "/omnible";
    const char* home_directory = std::getenv("HOME");
    if (home_directory != nullptr && home_directory[0] != '\0') {
        return std::string(home_directory) + "/.cache/omnible";
    }
    return std::string();
}

std::string HandleCacheFilePath(const std::string& address, AttAddressType type) {
    const std::string cache_root = ResolveHandleCacheRootDirectory();
    const std::string normalized_address = NormalizeAddressForCacheFileName(address);
    if (cache_root.empty() || normalized_address.empty()) return std::string();
    return cache_root + "/linux-direct-gatt-" + normalized_address + "-" + AddressTypeToken(type) + ".cache";
}

bool MatchesCharacteristic(const AttChannel::CharacteristicHandle& characteristic, const std::string& service_uuid,
                           const std::string& characteristic_uuid) {
    return linux_support::NormalizeUuid(characteristic.service_uuid) ==
               linux_support::NormalizeUuid(service_uuid) &&
           linux_support::NormalizeUuid(characteristic.characteristic_uuid) ==
               linux_support::NormalizeUuid(characteristic_uuid);
}

void UpsertCharacteristic(std::vector<AttChannel::CharacteristicHandle>* characteristics,
                          AttChannel::CharacteristicHandle characteristic) {
    if (characteristics == nullptr) return;
    for (std::size_t index = 0; index < characteristics->size(); ++index) {
        if (MatchesCharacteristic((*characteristics)[index], characteristic.service_uuid,
                                  characteristic.characteristic_uuid)) {
            (*characteristics)[index] = std::move(characteristic);
            return;
        }
    }
    characteristics->push_back(std::move(characteristic));
}

bool LoadCharacteristicCacheFile(const std::string& address, AttAddressType type,
                                 std::vector<AttChannel::CharacteristicHandle>* characteristics) {
    if (characteristics == nullptr) return false;
    const std::string cache_path = HandleCacheFilePath(address, type);
    if (cache_path.empty()) return false;
    std::ifstream input(cache_path.c_str());
    if (!input.is_open()) return false;

    std::string token;
    if (!(input >> token) || token != kHandleCacheMagic) return false;

    std::vector<AttChannel::CharacteristicHandle> loaded;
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
            std::string cached_type;
            if (!(input >> cached_type) || cached_type != AddressTypeToken(type)) return false;
            continue;
        }
        if (token != "char") return false;

        std::string service_uuid;
        std::string characteristic_uuid;
        std::string value_handle_text;
        std::string properties_text;
        if (!(input >> service_uuid >> characteristic_uuid >> value_handle_text >> properties_text)) return false;

        unsigned long value_handle = 0;
        unsigned long properties = 0;
        if (!ParseUnsignedText(value_handle_text, &value_handle) ||
            !ParseUnsignedText(properties_text, &properties) || value_handle == 0 ||
            value_handle > kLastHandle || properties > 0xffu) {
            return false;
        }

        AttChannel::CharacteristicHandle characteristic;
        characteristic.service_uuid = service_uuid;
        characteristic.characteristic_uuid = characteristic_uuid;
        characteristic.value_handle = static_cast<std::uint16_t>(value_handle);
        characteristic.properties = static_cast<std::uint8_t>(properties);
        UpsertCharacteristic(&loaded, std::move(characteristic));
    }
    if (loaded.empty()) return false;
    *characteristics = std::move(loaded);
    return true;
}
void SaveCharacteristicCacheFile(const std::string& address, AttAddressType type,
                                 const std::vector<AttChannel::CharacteristicHandle>& characteristics) {
    const std::string cache_path = HandleCacheFilePath(address, type);
    if (cache_path.empty()) return;
    if (characteristics.empty()) {
        std::remove(cache_path.c_str());
        return;
    }
    const std::string cache_directory = ParentDirectory(cache_path);
    if (cache_directory.empty() || !EnsureDirectoryExists(cache_directory)) return;

    const std::string temporary_path = cache_path + ".tmp";
    {
        std::ofstream output(temporary_path.c_str(), std::ios::trunc);
        if (!output.is_open()) return;
        output << kHandleCacheMagic << "\n";
        output << "address " << NormalizeAddressForCacheFileName(address) << "\n";
        output << "type " << AddressTypeToken(type) << "\n";
        for (std::size_t index = 0; index < characteristics.size(); ++index) {
            const AttChannel::CharacteristicHandle& characteristic = characteristics[index];
            if (characteristic.value_handle == 0) continue;
            std::ostringstream line;
            line << "char " << characteristic.service_uuid << ' ' << characteristic.characteristic_uuid << " 0x"
                 << std::hex << std::nouppercase << characteristic.value_handle << " 0x"
                 << static_cast<unsigned int>(characteristic.properties);
            output << line.str() << "\n";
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
std::string ErrnoText(int error_number) {
    return std::string(std::strerror(error_number)) + " (errno=" + std::to_string(error_number) + ").";
}

int OpenLeAttSocket(const std::string& address, AttAddressType type, int timeout_ms) {
    std::uint8_t raw[6] = {0, 0, 0, 0, 0, 0};
    if (!linux_support::AddressToLittleEndian(address, raw)) {
        throw AttChannelError(ErrorCode::InvalidArgument, "Invalid Bluetooth address: " + address);
    }

    const int fd = ::socket(PF_BLUETOOTH, SOCK_SEQPACKET, BTPROTO_L2CAP);
    if (fd < 0) {
        throw AttChannelError(linux_support::MapSocketErrno(errno),
                              "socket(PF_BLUETOOTH, SOCK_SEQPACKET, BTPROTO_L2CAP) failed: " + ErrnoText(errno));
    }

    try {
        sockaddr_l2 local;
        std::memset(&local, 0, sizeof(local));
        local.l2_family = AF_BLUETOOTH;
        local.l2_cid = htobs(kAttCid);
        local.l2_bdaddr_type = BDADDR_LE_PUBLIC;
        if (::bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) < 0) {
            throw AttChannelError(linux_support::MapSocketErrno(errno),
                                  std::string("bind(ATT CID) failed: ") + ErrnoText(errno));
        }

        bt_security security;
        std::memset(&security, 0, sizeof(security));
        // Do not force a pairing policy here. The kernel default lets the
        // controller use the security required by the peer's GATT attributes.
        security.level = BT_SECURITY_LOW;
        if (::setsockopt(fd, SOL_BLUETOOTH, BT_SECURITY, &security, sizeof(security)) < 0) {
            throw AttChannelError(linux_support::MapSocketErrno(errno),
                                  std::string("setsockopt(BT_SECURITY) failed: ") + ErrnoText(errno));
        }

        sockaddr_l2 remote;
        std::memset(&remote, 0, sizeof(remote));
        remote.l2_family = AF_BLUETOOTH;
        remote.l2_cid = htobs(kAttCid);
        remote.l2_bdaddr_type = type == AttAddressType::Random ? BDADDR_LE_RANDOM : BDADDR_LE_PUBLIC;
        std::memcpy(remote.l2_bdaddr.b, raw, sizeof(raw));

        const int flags = ::fcntl(fd, F_GETFL, 0);
        if (flags < 0) {
            throw AttChannelError(ErrorCode::OperationFailed,
                                  std::string("fcntl(F_GETFL) failed: ") + ErrnoText(errno));
        }
        if (::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            throw AttChannelError(ErrorCode::OperationFailed,
                                  std::string("fcntl(F_SETFL) failed: ") + ErrnoText(errno));
        }

        const int connect_result = ::connect(fd, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote));
        if (connect_result < 0 && errno != EINPROGRESS) {
            throw AttChannelError(linux_support::MapSocketErrno(errno),
                                  std::string("connect() failed: ") + ErrnoText(errno));
        }
        if (connect_result < 0) {
            pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            int ready = 0;
            do {
                ready = ::poll(&pfd, 1, timeout_ms);
            } while (ready < 0 && errno == EINTR);
            if (ready == 0) {
                throw AttChannelError(ErrorCode::Timeout, "Timed out establishing the LE ATT link.");
            }
            if (ready < 0) {
                throw AttChannelError(linux_support::MapSocketErrno(errno),
                                      std::string("poll() failed: ") + ErrnoText(errno));
            }
            int socket_error = 0;
            socklen_t size = sizeof(socket_error);
            if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &socket_error, &size) < 0) {
                throw AttChannelError(ErrorCode::OperationFailed,
                                      std::string("getsockopt(SO_ERROR) failed: ") + ErrnoText(errno));
            }
            if (socket_error != 0) {
                throw AttChannelError(linux_support::MapSocketErrno(socket_error),
                                      std::string("connect() failed: ") + ErrnoText(socket_error));
            }
        }

        if (::fcntl(fd, F_SETFL, flags) < 0) {
            throw AttChannelError(ErrorCode::OperationFailed,
                                  std::string("fcntl(restore) failed: ") + ErrnoText(errno));
        }
        return fd;
    } catch (...) {
        ::close(fd);
        throw;
    }
}

}  // namespace

std::string AttUuidFromBytes(const std::uint8_t* data, std::size_t size) {
    return UuidFromAtt(data, size);
}

bool AttUuidMatches(const std::uint8_t* data, std::size_t size, const std::string& expected) {
    return UuidMatches(data, size, expected);
}

const char* AttAddressTypeName(AttAddressType type) noexcept {
    return type == AttAddressType::Random ? "random" : "public";
}

AttChannel::AttChannel()
    : fd_(-1), att_mtu_(kDefaultAttMtu), address_type_(AttAddressType::Public), running_(false),
      pending_(false), expected_opcode_(0), response_failed_(false),
      characteristics_cached_(false), services_cached_(false), notifier_running_(false) {}

AttChannel::~AttChannel() { Disconnect(); }

void AttChannel::Connect(const std::string& address, const std::vector<AttAddressType>& types,
                         int timeout_ms) {
    Disconnect();
    if (timeout_ms <= 0) {
        throw AttChannelError(ErrorCode::InvalidArgument, "ATT connect timeout must be positive.");
    }

    std::vector<AttAddressType> candidates = types;
    if (candidates.empty()) {
        candidates.push_back(AttAddressType::Public);
        candidates.push_back(AttAddressType::Random);
    }

    std::string last_error;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        int opened = -1;
        try {
            opened = OpenLeAttSocket(address, candidates[index], timeout_ms);
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                fd_ = opened;
                address_ = address;
                address_type_ = candidates[index];
                att_mtu_ = kDefaultAttMtu;
                discovered_.clear();
                service_cache_.clear();
                handle_cache_.clear();
                characteristics_cached_ = false;
                services_cached_ = false;
            }
            running_ = true;
            pump_ = std::thread(&AttChannel::PumpLoop, this, opened);
            {
                std::lock_guard<std::mutex> lock(notify_mutex_);
                notifier_running_ = true;
            }
            notifier_ = std::thread(&AttChannel::NotifyLoop, this);
            // Sequence mirrors the reference connect(): seed the handle table
            // from disk, negotiate the MTU, verify the fixed provisioning
            // characteristic, then persist any handle discovered on the way. A
            // link that cannot reach the protocol characteristic fails here
            // instead of on the first A001.
            LoadCachedHandles();
            ExchangeMtu(timeout_ms);
            DiscoverProtocolCharacteristic(timeout_ms);
            SaveCachedHandles();
            return;
        } catch (const AttChannelError& error) {
            last_error = std::string(AttAddressTypeName(candidates[index])) + ": " + error.what();
            // ExchangeMtu, cache loading or protocol discovery can fail after
            // both threads started. Join them, then hand the descriptor to
            // Disconnect(), which is the single owner of the close.
            if (pump_.joinable()) pump_.join();
            StopNotifier();
            running_ = false;
            Disconnect();
        } catch (...) {
            if (pump_.joinable()) pump_.join();
            StopNotifier();
            running_ = false;
            Disconnect();
            throw;
        }
    }
    throw AttChannelError(ErrorCode::DeviceNotFound,
                          last_error.empty() ? "LE ATT connection failed." : last_error);
}
void AttChannel::Disconnect() noexcept {
    running_ = false;
    {
        // Wake a pump blocked in poll() so the 100 ms tick is not part of every
        // disconnect. The pump still owns the close below; shutdown only makes
        // the pending read return immediately.
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (fd_ >= 0) ::shutdown(fd_, SHUT_RDWR);
    }
    response_ready_.notify_all();
    StopNotifier();
    if (pump_.joinable()) pump_.join();
    {
        // The pump never touches fd_ directly: it owns the descriptor passed
        // at start. Closing here is therefore not a close/reuse race.
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
        discovered_.clear();
        service_cache_.clear();
        handle_cache_.clear();
        characteristics_cached_ = false;
        services_cached_ = false;
        address_.clear();
        att_mtu_ = kDefaultAttMtu;
    }
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        subscriptions_.clear();
    }
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        pending_ = false;
        response_failed_ = false;
        response_error_.clear();
        response_.clear();
    }
}

bool AttChannel::IsConnected() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return fd_ >= 0 && running_;
}

std::uint16_t AttChannel::AttMtu() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return att_mtu_;
}

std::uint16_t AttChannel::PayloadMtu() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return att_mtu_ > 3 ? static_cast<std::uint16_t>(att_mtu_ - 3) : 0;
}

const std::string& AttChannel::Address() const { return address_; }

AttAddressType AttChannel::AddressType() const { return address_type_; }

void AttChannel::PumpLoop(int fd) {
    // The pump starts before ExchangeMtu() updates att_mtu_. Allocating from the
    // initial 23 bytes would truncate every later 512-byte ATT PDU.
    std::vector<std::uint8_t> buffer(kRequestedAttMtu);
    while (running_) {
        pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        const int ready = ::poll(&pfd, 1, 100);
        if (ready == 0 || (ready < 0 && errno == EINTR)) continue;
        if (ready < 0) break;
        if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) break;

        const ssize_t received = ::read(fd, buffer.data(), buffer.size());
        if (received <= 0) {
            if (received < 0 && (errno == EINTR || errno == EAGAIN)) continue;
            break;
        }
        const std::vector<std::uint8_t> pdu(buffer.begin(), buffer.begin() + received);
        bool delivered_to_request = false;
        {
            std::lock_guard<std::mutex> lock(request_mutex_);
            if (pending_ && !pdu.empty() &&
                (pdu[0] == expected_opcode_ || pdu[0] == kAttErrorResponse)) {
                pending_ = false;
                response_ = pdu;
                delivered_to_request = true;
                response_ready_.notify_all();
            }
        }
        if (!delivered_to_request) HandlePdu(pdu);
    }
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        if (pending_) {
            pending_ = false;
            response_failed_ = true;
            response_error_ = "ATT link closed while waiting for a response.";
        }
    }
    running_ = false;
    response_ready_.notify_all();
}

void AttChannel::NotifyLoop() {
    for (;;) {
        Notification notification;
        {
            std::unique_lock<std::mutex> lock(notify_mutex_);
            notify_ready_.wait(lock, [this] {
                return !notifier_running_ || !notifications_.empty();
            });
            if (!notifier_running_ && notifications_.empty()) return;
            notification = std::move(notifications_.front());
            notifications_.pop_front();
        }
        if (!notification.callback) continue;
        try {
            notification.callback(std::move(notification.payload));
        } catch (...) {
        }
    }
}

void AttChannel::StopNotifier() {
    {
        std::lock_guard<std::mutex> lock(notify_mutex_);
        notifier_running_ = false;
        notifications_.clear();
    }
    notify_ready_.notify_all();
    if (notifier_.joinable()) notifier_.join();
}

void AttChannel::HandlePdu(const std::vector<std::uint8_t>& pdu) {
    if (pdu.empty()) return;
    if ((pdu[0] != kAttHandleValueNotification && pdu[0] != kAttHandleValueIndication) || pdu.size() < 3) {
        return;
    }
    const bool indication = pdu[0] == kAttHandleValueIndication;
    const std::uint16_t handle = linux_support::ReadLe16(pdu.data() + 1);
    ValueCallback callback;
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        const std::map<std::uint16_t, Subscription>::const_iterator found = subscriptions_.find(handle);
        if (found == subscriptions_.end()) return;
        callback = found->second.callback;
    }
    if (!callback) return;
    if (indication) {
        try {
            SendPdu(std::vector<std::uint8_t>(1, kAttHandleValueConfirmation), 1000);
        } catch (...) {
        }
    }
    Notification notification;
    notification.callback = callback;
    notification.payload.assign(pdu.begin() + 3, pdu.end());
    {
        std::lock_guard<std::mutex> lock(notify_mutex_);
        if (!notifier_running_) return;
        notifications_.push_back(std::move(notification));
    }
    notify_ready_.notify_one();
}

void AttChannel::SendPdu(const std::vector<std::uint8_t>& pdu, int timeout_ms) {
    std::lock_guard<std::mutex> lock(write_mutex_);
    int fd = -1;
    {
        std::lock_guard<std::mutex> state_lock(state_mutex_);
        fd = fd_;
    }
    if (fd < 0) throw AttChannelError(ErrorCode::NotConnected, "ATT channel is not connected.");
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    for (;;) {
        const ssize_t sent = ::write(fd, pdu.data(), pdu.size());
        if (sent == static_cast<ssize_t>(pdu.size())) return;
        if (sent >= 0) throw AttChannelError(ErrorCode::OperationFailed, "ATT write sent a partial packet.");
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if (std::chrono::steady_clock::now() >= deadline) {
                throw AttChannelError(ErrorCode::Timeout, "Timed out writing to the ATT socket.");
            }
            pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            ::poll(&pfd, 1, 20);
            continue;
        }
        throw AttChannelError(linux_support::MapSocketErrno(errno),
                              std::string("ATT write() failed: ") + ErrnoText(errno));
    }
}

std::vector<std::uint8_t> AttChannel::Request(const std::vector<std::uint8_t>& pdu,
                                              std::uint8_t expected_opcode, int timeout_ms) {
    if (!IsConnected()) throw AttChannelError(ErrorCode::NotConnected, "ATT channel is not connected.");
    if (timeout_ms <= 0) {
        throw AttChannelError(ErrorCode::InvalidArgument, "ATT request timeout must be positive.");
    }

    // IBlePeripheral may be called from more than one thread. Serialize whole
    // request/response exchanges so a parallel caller waits for its turn
    // instead of failing with Busy while the first request is in flight.
    std::unique_lock<std::timed_mutex> serial(request_serial_, std::defer_lock);
    const std::chrono::steady_clock::time_point serial_deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    if (!serial.try_lock_until(serial_deadline)) {
        throw AttChannelError(ErrorCode::Timeout, "Timed out waiting for another ATT request to finish.");
    }

    std::unique_lock<std::mutex> lock(request_mutex_);
    if (pending_) throw AttChannelError(ErrorCode::Busy, "Another ATT request is already in flight.");
    pending_ = true;
    expected_opcode_ = expected_opcode;
    response_.clear();
    response_failed_ = false;
    response_error_.clear();
    lock.unlock();

    try {
        SendPdu(pdu, timeout_ms);
    } catch (...) {
        lock.lock();
        pending_ = false;
        lock.unlock();
        throw;
    }

    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    lock.lock();
    while (pending_) {
        if (!running_) {
            pending_ = false;
            throw AttChannelError(ErrorCode::NotConnected, "ATT link closed before the response arrived.");
        }
        if (response_ready_.wait_until(lock, deadline) == std::cv_status::timeout && pending_) {
            pending_ = false;
            throw AttChannelError(ErrorCode::Timeout, "Timed out waiting for the ATT response.");
        }
    }
    if (response_failed_) {
        throw AttChannelError(ErrorCode::NotConnected, response_error_);
    }
    const std::vector<std::uint8_t> response = response_;
    lock.unlock();

    if (response.empty()) throw AttChannelError(ErrorCode::OperationFailed, "Empty ATT response.");
    if (response[0] == kAttErrorResponse) {
        if (response.size() < 5) {
            throw AttChannelError(ErrorCode::OperationFailed, "Malformed ATT error response.");
        }
        throw AttProtocolError(response[1], linux_support::ReadLe16(response.data() + 2), response[4]);
    }
    if (response[0] != expected_opcode) {
        throw AttChannelError(ErrorCode::OperationFailed, "Unexpected ATT response opcode.");
    }
    return response;
}

void AttChannel::ExchangeMtu(int timeout_ms) {
    std::vector<std::uint8_t> request;
    request.push_back(kAttExchangeMtuRequest);
    AppendLe16(&request, kRequestedAttMtu);
    try {
        const std::vector<std::uint8_t> response = Request(request, kAttExchangeMtuResponse, timeout_ms);
        if (response.size() >= 3) {
            const std::uint16_t server_mtu = linux_support::ReadLe16(response.data() + 1);
            std::lock_guard<std::mutex> lock(state_mutex_);
            att_mtu_ = std::max<std::uint16_t>(kDefaultAttMtu, std::min(kRequestedAttMtu, server_mtu));
        }
    } catch (const AttProtocolError&) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        att_mtu_ = kDefaultAttMtu;
    }
}
void AttChannel::LoadCachedHandles() {
    std::string address;
    AttAddressType type = AttAddressType::Public;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        address = address_;
        type = address_type_;
    }
    std::vector<CharacteristicHandle> cached;
    if (!LoadCharacteristicCacheFile(address, type, &cached)) return;
    std::lock_guard<std::mutex> lock(state_mutex_);
    for (std::size_t index = 0; index < cached.size(); ++index) {
        const CharacteristicHandle& characteristic = cached[index];
        handle_cache_[linux_support::NormalizeUuid(characteristic.service_uuid) + ":" +
                      linux_support::NormalizeUuid(characteristic.characteristic_uuid)] = characteristic;
    }
}

void AttChannel::SaveCachedHandles() {
    std::string address;
    AttAddressType type = AttAddressType::Public;
    std::vector<CharacteristicHandle> cached;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        address = address_;
        type = address_type_;
        for (std::map<std::string, CharacteristicHandle>::const_iterator it = handle_cache_.begin();
             it != handle_cache_.end(); ++it) {
            cached.push_back(it->second);
        }
    }
    try {
        SaveCharacteristicCacheFile(address, type, cached);
    } catch (...) {
    }
}

void AttChannel::DiscoverProtocolCharacteristic(int timeout_ms) {
    // Resolve the provisioning characteristic from the cached table when one is
    // known; otherwise walk only the two ranges it needs. A cached handle whose
    // properties no longer look like the protocol characteristic, or an ATT
    // "invalid handle" from a reshuffled table, forces one rediscovery. A peer
    // that cannot read or write the characteristic fails the connect here
    // instead of surfacing the problem on the first A001.
    CharacteristicHandle handle;
    try {
        handle = ResolveCharacteristic(kProtocolServiceUuid, kProtocolCharacteristicUuid, timeout_ms);
    } catch (const AttProtocolError& error) {
        if (!ShouldRediscover(error)) throw;
        RefreshCharacteristics(timeout_ms);
        handle = ResolveCharacteristic(kProtocolServiceUuid, kProtocolCharacteristicUuid, timeout_ms);
    }
    if (!linux_support::HasProperty(handle.properties, kPropertyRead) ||
        !linux_support::HasProperty(handle.properties, kPropertyWriteRequest | kPropertyWriteCommand)) {
        RefreshCharacteristics(timeout_ms);
        handle = ResolveCharacteristic(kProtocolServiceUuid, kProtocolCharacteristicUuid, timeout_ms);
    }
    if (!linux_support::HasProperty(handle.properties, kPropertyRead)) {
        throw AttChannelError(ErrorCode::NotSupported,
                              "The protocol characteristic does not support ATT read.");
    }
    if (!linux_support::HasProperty(handle.properties, kPropertyWriteRequest | kPropertyWriteCommand)) {
        throw AttChannelError(ErrorCode::NotSupported,
                              "The protocol characteristic does not support ATT write.");
    }
}

std::vector<AttChannel::ServiceRange> AttChannel::ReadPrimaryServices(int timeout_ms) {
    std::vector<ServiceRange> services;
    // The cursor is 32-bit on purpose: a std::uint16_t start would wrap to 0
    // and re-enter the loop instead of terminating when the peer's last range
    // ends at 0xffff.
    std::uint32_t cursor = kFirstHandle;
    while (cursor <= kLastHandle) {
        const std::uint16_t start = static_cast<std::uint16_t>(cursor);
        std::vector<std::uint8_t> request;
        request.push_back(kAttReadByGroupTypeRequest);
        AppendLe16(&request, start);
        AppendLe16(&request, kLastHandle);
        AppendLe16(&request, kPrimaryServiceUuid);
        std::vector<std::uint8_t> response;
        try {
            response = Request(request, kAttReadByGroupTypeResponse, timeout_ms);
        } catch (const AttProtocolError& error) {
            if (error.code() == kAttErrorAttributeNotFound) break;
            throw;
        }
        if (response.size() < 4) {
            throw AttChannelError(ErrorCode::OperationFailed, "Malformed ATT Read By Group Type response.");
        }
        const std::size_t entry = response[1];
        if (entry != 6 && entry != 20) {
            throw AttChannelError(ErrorCode::OperationFailed, "Unsupported service declaration length.");
        }
        std::uint16_t last_end = start;
        for (std::size_t offset = 2; offset + entry <= response.size(); offset += entry) {
            ServiceRange service;
            service.start_handle = linux_support::ReadLe16(response.data() + offset);
            service.end_handle = linux_support::ReadLe16(response.data() + offset + 2);
            service.uuid = UuidFromAtt(response.data() + offset + 4, entry - 4);
            last_end = service.end_handle;
            services.push_back(service);
        }
        if (last_end == kLastHandle || last_end < start) break;
        cursor = static_cast<std::uint32_t>(last_end) + 1;
    }
    return services;
}

std::vector<AttChannel::ServiceRange> AttChannel::CachedServices(int timeout_ms) {
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (services_cached_) return service_cache_;
    }
    const std::vector<ServiceRange> services = ReadPrimaryServices(timeout_ms);
    std::lock_guard<std::mutex> lock(state_mutex_);
    service_cache_ = services;
    // Mirrors Characteristics(): a peer that answered with no range at all is
    // left uncached so the next call re-reads instead of pinning the empty set.
    services_cached_ = !services.empty();
    return service_cache_;
}

std::vector<AttCharacteristicInfo> AttChannel::Characteristics(int timeout_ms) {
    if (!IsConnected()) throw AttChannelError(ErrorCode::NotConnected, "ATT channel is not connected.");
    // Rebuilding the table costs one ATT round trip per service, and the batch
    // path asks for it before every command, so an uncached walk here multiplies
    // into the serial connect chain. Connect(), Disconnect() and
    // ClearCachedCharacteristics() invalidate it; a peer that reshuffles its
    // GATT database is caught by the rediscovery path in ResolveCharacteristic().
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (characteristics_cached_) return discovered_;
    }
    const std::vector<ServiceRange> services = CachedServices(timeout_ms);
    std::vector<AttCharacteristicInfo> result;
    // The declaration response already carries the value handle, so the map
    // filled here is exactly what ResolveCharacteristic() would rebuild with a
    // second Read By Type per service. Collecting it costs nothing extra.
    std::map<std::string, CharacteristicHandle> resolved;
    for (std::size_t index = 0; index < services.size(); ++index) {
        const ServiceRange& service = services[index];
        std::uint16_t start = service.start_handle;
        while (start <= service.end_handle) {
            std::vector<std::uint8_t> request;
            request.push_back(kAttReadByTypeRequest);
            AppendLe16(&request, start);
            AppendLe16(&request, service.end_handle);
            AppendLe16(&request, kCharacteristicUuid);
            std::vector<std::uint8_t> response;
            try {
                response = Request(request, kAttReadByTypeResponse, timeout_ms);
            } catch (const AttProtocolError& error) {
                if (error.code() == kAttErrorAttributeNotFound) break;
                throw;
            }
            if (response.size() < 9) {
                throw AttChannelError(ErrorCode::OperationFailed, "Malformed ATT Read By Type response.");
            }
            const std::size_t entry = response[1];
            if (entry != 7 && entry != 21) {
                throw AttChannelError(ErrorCode::OperationFailed, "Unsupported characteristic declaration length.");
            }
            std::uint16_t last = start;
            for (std::size_t offset = 2; offset + entry <= response.size(); offset += entry) {
                AttCharacteristicInfo info;
                info.service_uuid = service.uuid;
                info.characteristic_uuid = UuidFromAtt(response.data() + offset + 5, entry - 5);
                info.properties = response[offset + 2];
                last = linux_support::ReadLe16(response.data() + offset);
                result.push_back(info);

                CharacteristicHandle handle;
                handle.service_uuid = service.uuid;
                handle.characteristic_uuid = info.characteristic_uuid;
                handle.value_handle = linux_support::ReadLe16(response.data() + offset + 3);
                handle.properties = info.properties;
                resolved[linux_support::NormalizeUuid(info.service_uuid) + ":" +
                         linux_support::NormalizeUuid(info.characteristic_uuid)] = handle;
            }
            if (last == kLastHandle || last < start) break;
            start = static_cast<std::uint16_t>(last + 1);
        }
    }
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        discovered_ = result;
        // Merge rather than assign: a handle resolved earlier by
        // ResolveCharacteristic() is still valid for this link, and dropping it
        // would force a re-read for a service this sweep did not cover.
        for (std::map<std::string, CharacteristicHandle>::const_iterator it = resolved.begin();
             it != resolved.end(); ++it) {
            handle_cache_[it->first] = it->second;
        }
        // An empty sweep is indistinguishable from a peer that answered
        // "attribute not found" for every range it did report, so it stays
        // uncached and the next call re-reads instead of pinning the empty
        // table for the rest of the link.
        characteristics_cached_ = !result.empty();
    }
    return result;
}

void AttChannel::RefreshCharacteristics(int timeout_ms) {
    ClearCachedCharacteristics();
    (void)Characteristics(timeout_ms);
}

void AttChannel::ClearCachedCharacteristics() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    service_cache_.clear();
    handle_cache_.clear();
    discovered_.clear();
    characteristics_cached_ = false;
    services_cached_ = false;
}

AttChannel::CharacteristicHandle AttChannel::FindCharacteristic(const ServiceRange& service,
                                                                const std::string& service_uuid,
                                                                const std::string& characteristic_uuid,
                                                                int timeout_ms) {
    std::uint16_t start = service.start_handle;
    while (start <= service.end_handle) {
        std::vector<std::uint8_t> request;
        request.push_back(kAttReadByTypeRequest);
        AppendLe16(&request, start);
        AppendLe16(&request, service.end_handle);
        AppendLe16(&request, kCharacteristicUuid);
        std::vector<std::uint8_t> response;
        try {
            response = Request(request, kAttReadByTypeResponse, timeout_ms);
        } catch (const AttProtocolError& error) {
            if (error.code() == kAttErrorAttributeNotFound) break;
            throw;
        }
        if (response.size() < 9) {
            throw AttChannelError(ErrorCode::OperationFailed, "Malformed ATT characteristic response.");
        }
        const std::size_t entry = response[1];
        if (entry != 7 && entry != 21) {
            throw AttChannelError(ErrorCode::OperationFailed, "Unsupported characteristic declaration length.");
        }
        std::uint16_t last = start;
        for (std::size_t offset = 2; offset + entry <= response.size(); offset += entry) {
            last = linux_support::ReadLe16(response.data() + offset);
            if (!UuidMatches(response.data() + offset + 5, entry - 5, characteristic_uuid)) continue;
            CharacteristicHandle handle;
            handle.service_uuid = service_uuid;
            handle.characteristic_uuid = UuidFromAtt(response.data() + offset + 5, entry - 5);
            if (handle.characteristic_uuid.empty()) handle.characteristic_uuid = characteristic_uuid;
            handle.value_handle = linux_support::ReadLe16(response.data() + offset + 3);
            handle.properties = response[offset + 2];
            return handle;
        }
        if (last == kLastHandle || last < start) break;
        start = static_cast<std::uint16_t>(last + 1);
    }
    throw AttChannelError(ErrorCode::NotSupported, "GATT characteristic was not found: " + characteristic_uuid);
}

AttChannel::CharacteristicHandle AttChannel::ResolveCharacteristic(const std::string& service_uuid,
                                                                   const std::string& characteristic_uuid,
                                                                   int timeout_ms) {
    const std::string key = linux_support::NormalizeUuid(service_uuid) + ":" +
                            linux_support::NormalizeUuid(characteristic_uuid);
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        const std::map<std::string, CharacteristicHandle>::const_iterator found = handle_cache_.find(key);
        if (found != handle_cache_.end()) return found->second;
    }
    const std::vector<ServiceRange> services = CachedServices(timeout_ms);
    for (std::size_t index = 0; index < services.size(); ++index) {
        if (linux_support::NormalizeUuid(services[index].uuid) ==
            linux_support::NormalizeUuid(service_uuid)) {
            const CharacteristicHandle handle =
                FindCharacteristic(services[index], service_uuid, characteristic_uuid, timeout_ms);
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                handle_cache_[key] = handle;
            }
            // Persist as soon as a handle is found, like the reference: a later
            // reconnect then skips the walk even if this link dies early.
            SaveCachedHandles();
            return handle;
        }
    }
    throw AttChannelError(ErrorCode::NotSupported, "GATT service was not found: " + service_uuid);
}

std::uint16_t AttChannel::FindCccdByService(const std::string& service_uuid,
                                            const CharacteristicHandle& characteristic, int timeout_ms) {
    const std::vector<ServiceRange> services = CachedServices(timeout_ms);
    for (std::size_t index = 0; index < services.size(); ++index) {
        if (linux_support::NormalizeUuid(services[index].uuid) ==
            linux_support::NormalizeUuid(service_uuid)) {
            return FindCccd(services[index], characteristic, timeout_ms);
        }
    }
    throw AttChannelError(ErrorCode::NotSupported, "GATT service was not found: " + service_uuid);
}

std::uint16_t AttChannel::FindCccd(const ServiceRange& service, const CharacteristicHandle& characteristic,
                                   int timeout_ms) {
    std::uint16_t start = static_cast<std::uint16_t>(characteristic.value_handle + 1);
    if (start <= characteristic.value_handle || start > service.end_handle) {
        throw AttChannelError(ErrorCode::NotSupported, "Characteristic has no descriptor range.");
    }
    while (start <= service.end_handle) {
        std::vector<std::uint8_t> request;
        request.push_back(kAttFindInformationRequest);
        AppendLe16(&request, start);
        AppendLe16(&request, service.end_handle);
        std::vector<std::uint8_t> response;
        try {
            response = Request(request, kAttFindInformationResponse, timeout_ms);
        } catch (const AttProtocolError& error) {
            if (error.code() == kAttErrorAttributeNotFound) break;
            throw;
        }
        if (response.size() < 2) {
            throw AttChannelError(ErrorCode::OperationFailed, "Malformed ATT Find Information response.");
        }
        const std::size_t format = response[1];
        const std::size_t entry = format == 0x01 ? 4 : (format == 0x02 ? 18 : 0);
        if (entry == 0 || (response.size() - 2) % entry != 0) {
            throw AttChannelError(ErrorCode::OperationFailed, "Malformed ATT Find Information entry.");
        }
        std::uint16_t last = 0;
        for (std::size_t offset = 2; offset + entry <= response.size(); offset += entry) {
            const std::uint16_t handle = linux_support::ReadLe16(response.data() + offset);
            last = handle;
            if (UuidMatches(response.data() + offset + 2, entry - 2,
                            "00002902-0000-1000-8000-00805f9b34fb")) {
                return handle;
            }
        }
        if (last == 0 || last == kLastHandle || last >= service.end_handle) break;
        start = static_cast<std::uint16_t>(last + 1);
    }
    throw AttChannelError(ErrorCode::NotSupported, "Characteristic has no CCCD descriptor.");
}
std::vector<std::uint8_t> AttChannel::Read(const std::string& service_uuid,
                                           const std::string& characteristic_uuid, int timeout_ms) {
    if (!IsConnected()) throw AttChannelError(ErrorCode::NotConnected, "ATT channel is not connected.");
    CharacteristicHandle handle = ResolveCharacteristic(service_uuid, characteristic_uuid, timeout_ms);
    if (!linux_support::HasProperty(handle.properties, kPropertyRead)) {
        throw AttChannelError(ErrorCode::NotSupported, "Characteristic does not support ATT read.");
    }

    const auto read_once = [&]() {
        std::vector<std::uint8_t> request;
        request.push_back(kAttReadRequest);
        AppendLe16(&request, handle.value_handle);
        const std::vector<std::uint8_t> response = Request(request, kAttReadResponse, timeout_ms);
        std::vector<std::uint8_t> value(response.begin() + 1, response.end());

        while (value.size() == static_cast<std::size_t>(att_mtu_ - 1)) {
            std::vector<std::uint8_t> blob;
            blob.push_back(kAttReadBlobRequest);
            AppendLe16(&blob, handle.value_handle);
            AppendLe16(&blob, static_cast<std::uint16_t>(value.size()));
            std::vector<std::uint8_t> chunk;
            try {
                chunk = Request(blob, kAttReadBlobResponse, timeout_ms);
            } catch (const AttProtocolError& error) {
                if (error.code() == kAttErrorAttributeNotFound || error.code() == 0x0b) break;
                throw;
            }
            if (chunk.size() <= 1) break;
            const std::size_t previous = value.size();
            value.insert(value.end(), chunk.begin() + 1, chunk.end());
            if (value.size() == previous) break;
        }
        return value;
    };

    try {
        return read_once();
    } catch (const AttProtocolError& error) {
        if (!ShouldRediscover(error)) throw;
    }
    RefreshCharacteristics(timeout_ms);
    handle = ResolveCharacteristic(service_uuid, characteristic_uuid, timeout_ms);
    return read_once();
}

void AttChannel::WriteRequest(const std::string& service_uuid, const std::string& characteristic_uuid,
                              const std::uint8_t* data, std::size_t size, int timeout_ms) {
    if (!IsConnected()) throw AttChannelError(ErrorCode::NotConnected, "ATT channel is not connected.");
    if (data == nullptr && size != 0) {
        throw AttChannelError(ErrorCode::InvalidArgument, "ATT write payload is null.");
    }
    if (size > PayloadMtu()) {
        throw AttChannelError(ErrorCode::InvalidArgument, "ATT payload exceeds the negotiated MTU.");
    }

    const auto write_once = [&]() {
        CharacteristicHandle handle = ResolveCharacteristic(service_uuid, characteristic_uuid, timeout_ms);
        if (!linux_support::HasProperty(handle.properties, kPropertyWriteRequest)) {
            throw AttChannelError(ErrorCode::NotSupported, "Characteristic does not support Write Request.");
        }
        std::vector<std::uint8_t> request;
        request.push_back(kAttWriteRequest);
        AppendLe16(&request, handle.value_handle);
        if (size != 0) request.insert(request.end(), data, data + size);
        Request(request, kAttWriteResponse, timeout_ms);
    };

    try {
        write_once();
    } catch (const AttProtocolError& error) {
        if (!ShouldRediscover(error)) throw;
        RefreshCharacteristics(timeout_ms);
        write_once();
    }
}

void AttChannel::WriteCommand(const std::string& service_uuid, const std::string& characteristic_uuid,
                              const std::uint8_t* data, std::size_t size, int timeout_ms) {
    if (!IsConnected()) throw AttChannelError(ErrorCode::NotConnected, "ATT channel is not connected.");
    if (data == nullptr && size != 0) {
        throw AttChannelError(ErrorCode::InvalidArgument, "ATT write payload is null.");
    }
    if (size > PayloadMtu()) {
        throw AttChannelError(ErrorCode::InvalidArgument, "ATT payload exceeds the negotiated MTU.");
    }
    const CharacteristicHandle handle = ResolveCharacteristic(service_uuid, characteristic_uuid, timeout_ms);
    if (!linux_support::HasProperty(handle.properties, kPropertyWriteCommand)) {
        throw AttChannelError(ErrorCode::NotSupported, "Characteristic does not support Write Command.");
    }
    std::vector<std::uint8_t> request;
    request.push_back(kAttWriteCommand);
    AppendLe16(&request, handle.value_handle);
    if (size != 0) request.insert(request.end(), data, data + size);
    SendPdu(request, timeout_ms);
}

void AttChannel::Subscribe(const std::string& service_uuid, const std::string& characteristic_uuid,
                           bool indicate, ValueCallback callback, int timeout_ms) {
    if (!IsConnected()) throw AttChannelError(ErrorCode::NotConnected, "ATT channel is not connected.");
    if (!callback) throw AttChannelError(ErrorCode::InvalidArgument, "Notification callback is empty.");
    const CharacteristicHandle handle = ResolveCharacteristic(service_uuid, characteristic_uuid, timeout_ms);
    const std::uint8_t required = indicate ? kPropertyIndicate : kPropertyNotify;
    if (!linux_support::HasProperty(handle.properties, required)) {
        throw AttChannelError(ErrorCode::NotSupported,
                              "Characteristic does not support the requested subscription.");
    }
    const std::uint16_t cccd = FindCccdByService(service_uuid, handle, timeout_ms);

    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        Subscription entry;
        entry.value_handle = handle.value_handle;
        entry.cccd_handle = cccd;
        entry.indicate = indicate;
        entry.callback = callback;
        subscriptions_[handle.value_handle] = entry;
    }

    std::vector<std::uint8_t> request;
    request.push_back(kAttWriteRequest);
    AppendLe16(&request, cccd);
    AppendLe16(&request, indicate ? 0x0002 : 0x0001);
    try {
        Request(request, kAttWriteResponse, timeout_ms);
    } catch (...) {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        subscriptions_.erase(handle.value_handle);
        throw;
    }
}

void AttChannel::Unsubscribe(const std::string& service_uuid, const std::string& characteristic_uuid,
                             int timeout_ms) {
    CharacteristicHandle handle;
    try {
        handle = ResolveCharacteristic(service_uuid, characteristic_uuid, timeout_ms);
    } catch (...) {
        return;
    }
    std::uint16_t cccd = 0;
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        const std::map<std::uint16_t, Subscription>::const_iterator found = subscriptions_.find(handle.value_handle);
        if (found == subscriptions_.end()) return;
        cccd = found->second.cccd_handle;
    }

    std::vector<std::uint8_t> request;
    request.push_back(kAttWriteRequest);
    AppendLe16(&request, cccd);
    AppendLe16(&request, 0x0000);
    try {
        Request(request, kAttWriteResponse, timeout_ms);
    } catch (...) {
    }
    std::lock_guard<std::mutex> lock(callback_mutex_);
    subscriptions_.erase(handle.value_handle);
}

} }  // namespace omnible::ble
