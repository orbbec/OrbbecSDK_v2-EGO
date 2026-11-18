#include "session/ScanSnapshot.h"
#include <cctype>
#include <map>

namespace omnible { namespace ble {
std::string DeviceKey(const DeviceInfo& info) {
    std::string key = info.address.empty() ? info.id : info.address;
    if (key.empty()) throw BleError(ErrorCode::InvalidArgument, "Peripheral has no stable identity.");
    bool mac = key.size() == 17 && info.address_type != AddressType::Opaque;
    for (std::size_t i = 0; mac && i < key.size(); ++i) {
        mac = i % 3 == 2 ? key[i] == ':' : std::isxdigit(static_cast<unsigned char>(key[i])) != 0;
    }
    if (mac) for (auto& character : key) character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
    return key;
}

ScanSnapshot::ScanSnapshot(std::vector<PeripheralPtr> peripherals) {
    std::map<std::string, std::size_t> indices;
    for (auto& peripheral : peripherals) {
        if (!peripheral) throw BleError(ErrorCode::InvalidArgument, "Null peripheral in scan snapshot.");
        auto info = peripheral->Info();
        auto key = DeviceKey(info);
        auto found = indices.find(key);
        if (found == indices.end()) {
            indices.emplace(std::move(key), entries_.size());
            entries_.push_back({std::move(info), std::move(peripheral)});
        } else {
            // Update metadata/handle without reordering the first discovered index.
            entries_[found->second] = {std::move(info), std::move(peripheral)};
        }
    }
}

const SnapshotEntry& ScanSnapshot::At(std::size_t index) const {
    if (index >= entries_.size()) throw BleError(ErrorCode::InvalidArgument, "Scan snapshot index out of range.");
    return entries_[index];
}
} }  // namespace omnible::ble
