#include "session/BleSession.h"
#include <set>

namespace omnible { namespace ble {
namespace {
struct LeaseRegistry {
    std::mutex mutex;
    std::set<std::string> keys;
};
LeaseRegistry& Leases() { static LeaseRegistry leases; return leases; }
void Acquire(const std::string& key) {
    auto& registry = Leases();
    std::lock_guard<std::mutex> lock(registry.mutex);
    if (!registry.keys.insert(key).second) throw BleError(ErrorCode::Busy, "Device already leased by another session.");
}
void Release(const std::string& key) noexcept {
    auto& registry = Leases();
    std::lock_guard<std::mutex> lock(registry.mutex);
    registry.keys.erase(key);
}
}  // namespace

BleSession::~BleSession() {
    try { Disconnect(); } catch (...) {
        // Native cleanup was attempted; destruction cannot leave a permanent lease.
        Release(lease_key_);
    }
}

void BleSession::Connect(const ScanSnapshot& snapshot, std::size_t index, const OperationContext& context) {
    context.Check();
    const auto& entry = snapshot.At(index);
    const auto key = DeviceKey(entry.device);
    std::lock_guard<std::mutex> lock(mutex_);
    DisconnectLocked();
    Acquire(key);
    lease_key_ = key;
    peripheral_ = entry.peripheral;
    try {
        peripheral_->Connect(context);
        context.Check();
        if (!peripheral_->IsConnected()) throw BleError(ErrorCode::NotConnected, "Native connect completed without a connection.");
    } catch (...) {
        // Keep the lease when cleanup fails. The caller can retry Disconnect().
        try { DisconnectLocked(); } catch (...) {}
        throw;
    }
}

void BleSession::DisconnectLocked() {
    if (peripheral_) peripheral_->Disconnect();
    peripheral_.reset();
    if (!lease_key_.empty()) Release(lease_key_);
    lease_key_.clear();
}
void BleSession::Disconnect() {
    std::lock_guard<std::mutex> lock(mutex_);
    DisconnectLocked();
}
bool BleSession::IsConnected() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return peripheral_ && peripheral_->IsConnected();
}
IBlePeripheral& BleSession::Connected() const {
    if (!peripheral_ || !peripheral_->IsConnected()) throw BleError(ErrorCode::NotConnected, "Session has no connected device.");
    return *peripheral_;
}
std::uint16_t BleSession::GetMtu(const OperationContext& context) {
    std::lock_guard<std::mutex> lock(mutex_);
    context.Check();
    return Connected().GetMtu(context);
}
std::vector<ServiceInfo> BleSession::Services(const OperationContext& context) {
    std::lock_guard<std::mutex> lock(mutex_);
    context.Check();
    return Connected().Services(context);
}
Bytes BleSession::Read(const CharacteristicId& id, const OperationContext& context) {
    std::lock_guard<std::mutex> lock(mutex_);
    context.Check();
    return Connected().Read(id, context);
}
void BleSession::WriteRequest(const CharacteristicId& id, const Bytes& data, const OperationContext& context) {
    std::lock_guard<std::mutex> lock(mutex_);
    context.Check();
    Connected().WriteRequest(id, data, context);
}
void BleSession::WriteCommand(const CharacteristicId& id, const Bytes& data, const OperationContext& context) {
    std::lock_guard<std::mutex> lock(mutex_);
    context.Check();
    Connected().WriteCommand(id, data, context);
}
} }  // namespace omnible::ble
