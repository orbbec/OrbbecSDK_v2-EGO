#pragma once

// Language level: C++11. LE ATT transport over an L2CAP socket (CID 4).
//
// One pump thread owns every read from the socket. Requests are serialized, so
// a caller waiting for a response never competes with notifications: the pump
// delivers either to the pending request or to the registered value callback.

#include "platform/BleError.h"
#include "platform/BleTypes.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace omnible { namespace ble {

enum class AttAddressType { Public, Random };

struct AttCharacteristicInfo {
    std::string service_uuid;
    std::string characteristic_uuid;
    std::uint8_t properties = 0;
};

// Derives from BleError so an ATT timeout or a closed link keeps its
// ErrorCode when it crosses IBlePeripheral into the public C API. A plain
// std::runtime_error would be flattened to OPERATION_FAILED there.
class AttChannelError : public BleError {
public:
    explicit AttChannelError(const std::string& message)
        : BleError(ErrorCode::OperationFailed, message) {}
    AttChannelError(ErrorCode code, const std::string& message)
        : BleError(code, message) {}
};

class AttChannel {
public:
    struct CharacteristicHandle {
        std::string service_uuid;
        std::string characteristic_uuid;
        std::uint16_t value_handle = 0;
        std::uint8_t properties = 0;
    };

    AttChannel();
    ~AttChannel();

    AttChannel(const AttChannel&) = delete;
    AttChannel& operator=(const AttChannel&) = delete;

    // Connects, starts the pump and exchanges the ATT MTU. Each address type is
    // tried in order; the caller passes Unknown results as Public, Random.
    void Connect(const std::string& address, const std::vector<AttAddressType>& types, int timeout_ms);
    // Stops the pump, closes the socket and revokes every subscription.
    void Disconnect() noexcept;

    bool IsConnected() const;
    std::uint16_t AttMtu() const;
    std::uint16_t PayloadMtu() const;
    const std::string& Address() const;
    AttAddressType AddressType() const;

    // Discovers every primary service and its characteristics, then caches the
    // table for the life of the link. Repeat calls are a copy, not a walk.
    std::vector<AttCharacteristicInfo> Characteristics(int timeout_ms);
    // Rebuilds the cached service/characteristic map after the peer changes.
    void RefreshCharacteristics(int timeout_ms);
    std::vector<std::uint8_t> Read(const std::string& service_uuid, const std::string& characteristic_uuid,
                                   int timeout_ms);
    void WriteRequest(const std::string& service_uuid, const std::string& characteristic_uuid,
                      const std::uint8_t* data, std::size_t size, int timeout_ms);
    void WriteCommand(const std::string& service_uuid, const std::string& characteristic_uuid,
                      const std::uint8_t* data, std::size_t size, int timeout_ms);

    // Writes the CCCD and registers `callback` for every later notification.
    void Subscribe(const std::string& service_uuid, const std::string& characteristic_uuid, bool indicate,
                   ValueCallback callback, int timeout_ms);
    void Unsubscribe(const std::string& service_uuid, const std::string& characteristic_uuid, int timeout_ms);

private:
    struct ServiceRange {
        std::uint16_t start_handle = 0;
        std::uint16_t end_handle = 0;
        std::string uuid;
    };
    struct Subscription {
        std::uint16_t value_handle = 0;
        std::uint16_t cccd_handle = 0;
        bool indicate = false;
        ValueCallback callback;
    };

    struct Notification {
        ValueCallback callback;
        Bytes payload;
    };

    void PumpLoop(int fd);
    void NotifyLoop();
    void HandlePdu(const std::vector<std::uint8_t>& pdu);
    void StopNotifier();
    void ClearCachedCharacteristics();
    // Disk-backed handle cache. The peer's GATT handle table is stable across
    // reconnects, so persisting it keeps a fresh link from re-walking the same
    // services. Loaded on Connect(), refreshed whenever a handle is resolved.
    void LoadCachedHandles();
    void SaveCachedHandles();
    void SendPdu(const std::vector<std::uint8_t>& pdu, int timeout_ms);
    std::vector<std::uint8_t> Request(const std::vector<std::uint8_t>& pdu, std::uint8_t expected_opcode,
                                      int timeout_ms);
    void ExchangeMtu(int timeout_ms);
    // Walks (or reuses a cached handle for) the fixed provisioning service and
    // characteristic. Connect() runs this so a link that comes up but cannot
    // reach the protocol characteristic fails immediately, exactly like the
    // reference direct-GATT path, instead of failing later on the first A001.
    void DiscoverProtocolCharacteristic(int timeout_ms);
    std::vector<ServiceRange> ReadPrimaryServices(int timeout_ms);
    std::vector<ServiceRange> CachedServices(int timeout_ms);
    CharacteristicHandle FindCharacteristic(const ServiceRange& service, const std::string& service_uuid,
                                            const std::string& characteristic_uuid, int timeout_ms);
    std::uint16_t FindCccd(const ServiceRange& service, const CharacteristicHandle& characteristic,
                           int timeout_ms);
    CharacteristicHandle ResolveCharacteristic(const std::string& service_uuid,
                                               const std::string& characteristic_uuid, int timeout_ms);
    std::uint16_t FindCccdByService(const std::string& service_uuid,
                                    const CharacteristicHandle& characteristic, int timeout_ms);

    int fd_;
    std::uint16_t att_mtu_;
    std::string address_;
    AttAddressType address_type_;
    std::atomic<bool> running_;
    std::thread pump_;
    std::mutex request_mutex_;
    std::timed_mutex request_serial_;
    std::mutex write_mutex_;
    std::mutex callback_mutex_;
    // Guards fd_, att_mtu_, address_, address_type_ and discovered_. Mutable
    // because the const accessors IsConnected(), AttMtu() and PayloadMtu() read
    // fd_/att_mtu_ under this same lock.
    mutable std::mutex state_mutex_;
    std::condition_variable response_ready_;
    bool pending_;
    std::uint8_t expected_opcode_;
    std::vector<std::uint8_t> response_;
    bool response_failed_;
    std::string response_error_;
    std::map<std::uint16_t, Subscription> subscriptions_;
    std::vector<AttCharacteristicInfo> discovered_;
    std::vector<ServiceRange> service_cache_;
    std::map<std::string, CharacteristicHandle> handle_cache_;
    // Two flags, not one: the primary-service ranges and the characteristic
    // table are cached separately. ResolveCharacteristic() only needs the
    // ranges, so gating its cache on "the characteristic table is known" made
    // it re-read Read By Group Type on every call on any path that never
    // enumerated the full table.
    bool characteristics_cached_;
    bool services_cached_;
    std::thread notifier_;
    std::mutex notify_mutex_;
    std::condition_variable notify_ready_;
    std::deque<Notification> notifications_;
    bool notifier_running_;
};

// ATT UUIDs arrive little-endian on the wire. These helpers decode both the
// 16-bit and 128-bit forms.
std::string AttUuidFromBytes(const std::uint8_t* data, std::size_t size);
bool AttUuidMatches(const std::uint8_t* data, std::size_t size, const std::string& expected);

const char* AttAddressTypeName(AttAddressType type) noexcept;

} }  // namespace omnible::ble
