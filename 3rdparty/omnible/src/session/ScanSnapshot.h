#pragma once
#include "platform/IBlePeripheral.h"
#include <vector>

namespace omnible { namespace ble {

struct SnapshotEntry {
    DeviceInfo device;
    PeripheralPtr peripheral;
};

// Owns immutable metadata plus strong peripheral references; sessions retain their
// own references, so destroying the snapshot cannot invalidate a connected session.
class ScanSnapshot {
public:
    explicit ScanSnapshot(std::vector<PeripheralPtr> peripherals);
    const std::vector<SnapshotEntry>& Entries() const noexcept { return entries_; }
    const SnapshotEntry& At(std::size_t index) const;
private:
    std::vector<SnapshotEntry> entries_;
};

// MAC addresses are case-insensitive. Opaque platform identifiers are unchanged.
std::string DeviceKey(const DeviceInfo& info);

} }  // namespace omnible::ble
