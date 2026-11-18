#pragma once
#include "session/ScanSnapshot.h"
#include <mutex>

namespace omnible { namespace ble {

// One serialized connection session. User callbacks must not reenter this session.
// Device leases are process-wide, including separate snapshots of the same address.
class BleSession {
public:
    BleSession() = default;
    ~BleSession();
    BleSession(const BleSession&) = delete;
    BleSession& operator=(const BleSession&) = delete;
    void Connect(const ScanSnapshot& snapshot, std::size_t index, const OperationContext& context = {});
    void Disconnect();
    bool IsConnected() const;
    std::uint16_t GetMtu(const OperationContext& context = {});
    std::vector<ServiceInfo> Services(const OperationContext& context = {});
    Bytes Read(const CharacteristicId& id, const OperationContext& context = {});
    void WriteRequest(const CharacteristicId& id, const Bytes& data, const OperationContext& context = {});
    void WriteCommand(const CharacteristicId& id, const Bytes& data, const OperationContext& context = {});
private:
    void DisconnectLocked();
    IBlePeripheral& Connected() const;
    mutable std::mutex mutex_;
    PeripheralPtr peripheral_;
    std::string lease_key_;
};

} }  // namespace omnible::ble
