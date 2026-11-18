#include "platform/linux/LinuxBackend.h"

#include "platform/CallbackGate.h"
#include "platform/linux/BluezBus.h"
#include "platform/linux/BluezMessages.h"
#include "platform/linux/LinuxBackendInternal.h"
#include "platform/linux/LinuxSupport.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace omnible { namespace ble {
namespace {

using namespace omnible::ble::linux_bluez;

const char kBluezService[] = "org.bluez";
const char kAdapterInterface[] = "org.bluez.Adapter1";
const char kDeviceInterface[] = "org.bluez.Device1";
const char kPropertiesInterface[] = "org.freedesktop.DBus.Properties";
const char kObjectManagerInterface[] = "org.freedesktop.DBus.ObjectManager";

const int kCallTimeoutMs = 5000;
const int kStopDiscoveryTimeoutMs = 5000;
const std::chrono::milliseconds kStopDiscoveryPoll(50);

DBusMessage* PropertyGet(const std::string& path, const std::string& interface,
                         const std::string& property) {
    DBusMessage* message = NewMethodCall(kBluezService, path, kPropertiesInterface, "Get");
    AppendStringArg(message, interface);
    AppendStringArg(message, property);
    return message;
}

void SetDiscoveryFilter(BluezBus* bus, const std::string& adapter_path, int timeout_ms) {
    DBusMessage* message = NewMethodCall(kBluezService, adapter_path, kAdapterInterface,
                                         "SetDiscoveryFilter");
    try {
        AppendStringVariantDictArg(message, "Transport", "le");
        DBusMessage* reply = nullptr;
        try {
            bus->Call(message, &reply, timeout_ms);
        } catch (const BleError&) {
            // Newer BlueZ accepts the filter; older kernels may reject the
            // dictionary shape. Discovery still works, so this is not fatal.
        }
        if (reply != nullptr) dbus_message_unref(reply);
    } catch (...) {
        dbus_message_unref(message);
        throw;
    }
    dbus_message_unref(message);
}

void CallNoReply(BluezBus* bus, const std::string& path, const std::string& interface,
                 const std::string& method, int timeout_ms) {
    DBusMessage* message = NewMethodCall(kBluezService, path, interface, method);
    DBusMessage* reply = nullptr;
    try {
        bus->Call(message, &reply, timeout_ms);
        if (reply != nullptr) dbus_message_unref(reply);
    } catch (...) {
        dbus_message_unref(message);
        throw;
    }
    dbus_message_unref(message);
}

class LinuxAdapter;

struct ScanState {
    std::map<std::string, DeviceInfo> devices;
    std::map<std::string, std::string> adapter_paths;
    // BlueZ commonly announces a device first with only a MAC-style Alias and
    // publishes Name/real Alias later. Keep that name when the scan response
    // for the same address arrives without one.
    std::map<std::string, std::string> names;
    std::vector<std::string> order;
    std::shared_ptr<CallbackGate> gate;
};

class LinuxAdapter final : public IBleAdapter {
public:
    LinuxAdapter(std::shared_ptr<BluezBus> bus, std::string path, AdapterInfo info)
        : bus_(std::move(bus)), path_(std::move(path)), info_(std::move(info)),
          powered_(false), scanning_(false), running_(false), match_registered_(false) {}

    ~LinuxAdapter() override { try { StopScan(); } catch (...) {} }

    AdapterInfo Info() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return info_;
    }

    bool IsPowered(const OperationContext& context) override {
        context.Check();
        std::lock_guard<std::mutex> lock(mutex_);
        return powered_;
    }

    // Powers the adapter before StartDiscovery. BlueZ returns NotReady for a
    // powered-off controller, and callers expect the adapter layer to bring it
    // up rather than surfacing a raw D-Bus error.
    void EnsurePowered(const OperationContext& context) {
        context.Check();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (powered_) return;
        }
        DBusMessage* set = NewMethodCall(kBluezService, path_, kPropertiesInterface, "Set");
        DBusMessage* reply = nullptr;
        try {
            AppendStringArg(set, kAdapterInterface);
            AppendStringArg(set, "Powered");
            AppendBoolVariantArg(set, true);
            bus_->Call(set, &reply, context.BoundedWaitMs(std::chrono::milliseconds(kCallTimeoutMs)));
        } catch (...) {
            dbus_message_unref(set);
            if (reply != nullptr) dbus_message_unref(reply);
            throw;
        }
        dbus_message_unref(set);
        if (reply != nullptr) dbus_message_unref(reply);
        std::lock_guard<std::mutex> lock(mutex_);
        powered_ = true;
    }

    void StartScan(ScanCallback callback, const OperationContext& context) override {
        if (!callback) throw BleError(ErrorCode::InvalidArgument, "Scan callback is empty.");
        context.Check();
        EnsurePowered(context);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (scanning_) throw BleError(ErrorCode::Busy, "This Linux adapter already owns a scan.");
            scanning_ = true;
            scan_.reset(new ScanState());
            scan_->gate = std::make_shared<CallbackGate>();
            running_ = true;
            callback_ = callback;
        }
        const std::string rule = "type='signal',sender='org.bluez',"
                                 "interface='org.freedesktop.DBus.ObjectManager'";
        const std::string property_rule = "type='signal',sender='org.bluez',"
                                          "interface='org.freedesktop.DBus.Properties',"
                                          "member='PropertiesChanged'";

        bus_->SetSignalSink([this](DBusMessage* message) { OnSignal(message); });
        try {
            if (!match_registered_) {
                bus_->AddSignalMatch(rule, kCallTimeoutMs);
                bus_->AddSignalMatch(property_rule, kCallTimeoutMs);
                match_registered_ = true;
            }
            SetDiscoveryFilter(bus_.get(), path_, kCallTimeoutMs);
            CallNoReply(bus_.get(), path_, kAdapterInterface, "StartDiscovery", kCallTimeoutMs);
        } catch (...) {
            try { StopScan(); } catch (...) {}
            throw;
        }
        // BlueZ keeps devices in its object cache between scans and only
        // re-emits InterfacesAdded for newly seen addresses. Seed the snapshot
        // so a scan reports the cached devices exactly like the baseline.
        SeedCachedDevices();
        pump_ = std::thread(&LinuxAdapter::PumpLoop, this);
    }

    void StopScan() override {
        std::shared_ptr<CallbackGate> gate;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            gate = scan_.get() != nullptr ? scan_->gate : std::shared_ptr<CallbackGate>();
            running_ = false;
            scanning_ = false;
        }
        if (gate) gate->Close();
        if (pump_.joinable()) pump_.join();

        try {
            CallNoReply(bus_.get(), path_, kAdapterInterface, "StopDiscovery", kCallTimeoutMs);
        } catch (...) {
        }

        // The baseline waits for Discovering=false; a device that keeps the
        // adapter busy must not turn StopScan into an unbounded wait.
        const std::chrono::steady_clock::time_point deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(kStopDiscoveryTimeoutMs);
        while (std::chrono::steady_clock::now() < deadline) {
            bool discovering = false;
            if (TryDiscovering(&discovering) && !discovering) break;
            std::this_thread::sleep_for(kStopDiscoveryPoll);
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            // ScanResults() is part of the contract after StopScan(): the public
            // C API stops discovery and then reads the snapshot. Keep the
            // collected devices; StartScan clears them for the next run.
            callback_ = ScanCallback();
        }
    }

    // Reads the live Device1 properties for one cached device. BlueZ keeps
    // these values even after it stops advertising, which is what the baseline
    // observed through Device1.Name / RSSI when collecting scan results.
    bool TryReadLiveDevice(const std::string& device_path, BluezDeviceRecord* record) {
        if (!bus_ || record == nullptr) return false;
        DBusMessage* request = NewMethodCall(kBluezService, device_path, kPropertiesInterface,
                                             "GetAll");
        AppendStringArg(request, kDeviceInterface);
        DBusMessage* reply = nullptr;
        try {
            if (!bus_->TryCall(request, &reply, nullptr, nullptr, kCallTimeoutMs) || reply == nullptr) {
                if (reply != nullptr) dbus_message_unref(reply);
                return false;
            }
            BluezPropertyMap properties;
            const bool decoded = DecodePropertyDictionary(reply, &properties);
            dbus_message_unref(reply);
            if (!decoded) return false;
            if (properties.has_name) record->name = properties.name;
            if (properties.has_alias) record->alias = properties.alias;
            if (properties.has_rssi) {
                record->has_rssi = true;
                record->rssi = properties.rssi;
            }
            if (properties.has_connectable) {
                record->has_connectable = true;
                record->connectable = properties.connectable;
            }
            if (properties.has_address_type) record->address_type = properties.address_type;
            return true;
        } catch (...) {
            if (reply != nullptr) dbus_message_unref(reply);
        }
        return false;
    }

    void MaybeRefreshFromCache(std::vector<BluezDeviceRecord>* devices) {
        if (!bus_) return;
        DBusMessage* request = NewMethodCall(kBluezService, "/", kObjectManagerInterface,
                                             "GetManagedObjects");
        DBusMessage* reply = nullptr;
        std::vector<BluezAdapterRecord> adapters;
        try {
            if (!bus_->TryCall(request, &reply, nullptr, nullptr, kCallTimeoutMs) || reply == nullptr) {
                if (reply != nullptr) dbus_message_unref(reply);
                return;
            }
            DecodeManagedObjects(reply, devices, &adapters);
            dbus_message_unref(reply);
        } catch (...) {
            if (reply != nullptr) dbus_message_unref(reply);
        }
    }

    void SeedCachedDevices() {
        DBusMessage* request = NewMethodCall(kBluezService, "/", kObjectManagerInterface,
                                             "GetManagedObjects");
        DBusMessage* reply = nullptr;
        std::vector<BluezDeviceRecord> devices;
        std::vector<BluezAdapterRecord> adapters;
        try {
            bus_->Call(request, &reply, kCallTimeoutMs);
            DecodeManagedObjects(reply, &devices, &adapters);
        } catch (...) {
            if (reply != nullptr) dbus_message_unref(reply);
            return;
        }
        dbus_message_unref(reply);
        for (std::size_t index = 0; index < devices.size(); ++index) {
            const BluezDeviceRecord& record = devices[index];
            if (record.address.empty()) continue;
            std::string adapter_path = record.adapter_path;
            if (adapter_path.empty()) adapter_path = path_;
            UpdateDevice(record.address, record.name, record.alias, record.address_type, record.has_rssi,
                         record.rssi, record.has_connectable, record.connectable, adapter_path);
        }
    }

    static void ApplyLiveDevice(const BluezDeviceRecord& record, DeviceInfo* info) {
        if (info == nullptr) return;
        std::string name = record.name;
        if (name.empty() && !record.alias.empty() && !LooksLikeMacAddress(record.alias)) {
            name = record.alias;
        }
        info->name = name;
        if (record.address_type != AddressType::Unknown) info->address_type = record.address_type;
        if (record.has_rssi) info->rssi = record.rssi;
        if (record.has_connectable) info->connectable = record.connectable;
    }

    bool IsScanning() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return scanning_;
    }

    std::vector<PeripheralPtr> ScanResults(const OperationContext& context) override {
        context.Check();
        std::vector<DeviceInfo> snapshot;
        std::vector<std::string> device_paths;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (scan_.get() == nullptr) return std::vector<PeripheralPtr>();
            for (std::size_t index = 0; index < scan_->order.size(); ++index) {
                const std::map<std::string, DeviceInfo>::const_iterator found =
                    scan_->devices.find(scan_->order[index]);
                if (found == scan_->devices.end()) continue;
                snapshot.push_back(found->second);
                const std::map<std::string, std::string>::const_iterator adapter =
                    scan_->adapter_paths.find(scan_->order[index]);
                // Device1.Adapter is authoritative. The path fallback only
                // covers an older BlueZ that omits the property.
                device_paths.push_back(adapter != scan_->adapter_paths.end() && !adapter->second.empty()
                                           ? BluezDevicePath(adapter->second, found->second.address)
                                           : BluezDevicePath(path_, found->second.address));
            }
        }
        // The cached name can change while the scan runs (BlueZ publishes
        // Name after the first advertisement). Read the current value for the
        // devices that are still in BlueZ's object cache so this snapshot
        // matches what Device1.Name would return, and drop entries the cache
        // no longer owns.
        std::vector<BluezDeviceRecord> current;
        MaybeRefreshFromCache(&current);
        std::map<std::string, BluezDeviceRecord> cached;
        for (std::size_t index = 0; index < current.size(); ++index) {
            if (!current[index].address.empty()) cached[current[index].address] = current[index];
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (scan_.get() == nullptr) return std::vector<PeripheralPtr>();
            for (std::size_t index = 0; index < snapshot.size(); ++index) {
                const std::map<std::string, BluezDeviceRecord>::const_iterator found =
                    cached.find(snapshot[index].address);
                if (found == cached.end()) continue;
                BluezDeviceRecord live = found->second;
                // GetManagedObjects omits RSSI in idle state. Only devices with
                // no recorded RSSI need one extra read; limiting it keeps
                // StopScan from issuing a call for every cached device.
                if (snapshot[index].rssi == 0 &&
                    TryReadLiveDevice(BluezDevicePath(path_, snapshot[index].address), &live)) {
                    ApplyLiveDevice(live, &snapshot[index]);
                } else {
                    ApplyLiveDevice(found->second, &snapshot[index]);
                }
            }
        }
        std::vector<PeripheralPtr> result;
        result.reserve(snapshot.size());
        for (std::size_t index = 0; index < snapshot.size(); ++index) {
            // A recorded device without an RSSI was never refreshed by an
            // advertisement during this scan: it is a stale BlueZ cache entry
            // the baseline never reported because it is not connectable.
            if (snapshot[index].rssi == 0) continue;
            result.push_back(CreateLinuxPeripheral(snapshot[index], device_paths[index]));
        }
        return result;
    }

    std::string path() const { return path_; }

    // The adapter instance is created from a cached GetManagedObjects reply;
    // this records the powered flag observed there without a second round trip.
    void SetPoweredFromCache(bool powered) {
        std::lock_guard<std::mutex> lock(mutex_);
        powered_ = powered;
    }

private:
    bool TryDiscovering(bool* discovering) {
        DBusMessage* request = PropertyGet(path_, kAdapterInterface, "Discovering");
        DBusMessage* reply = nullptr;
        std::string name;
        std::string message;
        const bool ok = bus_->TryCall(request, &reply, &name, &message, kCallTimeoutMs);
        dbus_message_unref(request);
        if (!ok || reply == nullptr) {
            if (reply != nullptr) dbus_message_unref(reply);
            return false;
        }
        BluezPropertyMap properties;
        const bool decoded = DecodeVariantProperty(reply, "Discovering", &properties) &&
                             properties.has_discovering;
        if (decoded && discovering != nullptr) *discovering = properties.discovering;
        dbus_message_unref(reply);
        return decoded;
    }

    void PumpLoop() {
        while (running_) bus_->DispatchOnce(100);
    }

    void OnSignal(DBusMessage* message) {
        if (message == nullptr) return;
        const char* interface = dbus_message_get_interface(message);
        const char* member = dbus_message_get_member(message);
        const char* signal_path = dbus_message_get_path(message);
        if (interface == nullptr || member == nullptr || signal_path == nullptr) return;
        const std::string interface_name(interface);
        const std::string member_name(member);
        if (interface_name == kObjectManagerInterface && member_name == "InterfacesAdded") {
            HandleInterfacesAdded(message);
        } else if (interface_name == kPropertiesInterface && member_name == "PropertiesChanged") {
            HandlePropertiesChanged(message, signal_path);
        } else if (interface_name == kObjectManagerInterface && member_name == "InterfacesRemoved") {
            HandleInterfacesRemoved(message);
        }
    }

    void HandleInterfacesRemoved(DBusMessage* message) {
        const std::string object_path = InterfacesAddedPath(message);
        if (!object_path.empty() && object_path.rfind(path_ + "/dev_", 0) != 0) return;
        const std::string address = AddressFromPath(object_path);
        if (address.empty()) return;
        std::lock_guard<std::mutex> lock(mutex_);
        if (scan_.get() == nullptr) return;
        scan_->names.erase(address);
        scan_->devices.erase(address);
        scan_->adapter_paths.erase(address);
        const std::vector<std::string>::iterator found =
            std::find(scan_->order.begin(), scan_->order.end(), address);
        if (found != scan_->order.end()) scan_->order.erase(found);
    }

    void HandleInterfacesAdded(DBusMessage* message) {
        BluezDeviceRecord record;
        if (!DecodeInterfacesAdded(message, &record)) return;
        const std::string signal_path = InterfacesAddedPath(message);
        if (!signal_path.empty() && signal_path.rfind(path_ + "/dev_", 0) != 0) {
            return;
        }
        if (record.address.empty()) return;

        UpdateDevice(record.address, record.name, record.alias, record.address_type, record.has_rssi,
                     record.rssi, record.has_connectable, record.connectable, record.adapter_path);
    }

    // BlueZ usually emits a device first with only a MAC-style Alias and fills
    // in Name later through PropertiesChanged. The baseline calls name() on
    // Device1, so both the initial record and later updates must be honoured.
    void HandlePropertiesChanged(DBusMessage* message, const char* signal_path) {
        const std::string object_path(signal_path);
        if (object_path.rfind(path_ + "/dev_", 0) != 0) return;
        BluezPropertyMap properties;
        std::string changed_interface;
        if (!DecodePropertiesChanged(message, &properties, &changed_interface)) return;
        if (changed_interface != kDeviceInterface) return;

        const std::string address = properties.has_address ? properties.address : AddressFromPath(object_path);
        if (address.empty()) return;
        std::string name = properties.has_name ? properties.name : std::string();
        if (name.empty() && properties.has_alias && !LooksLikeMacAddress(properties.alias)) {
            name = properties.alias;
        }
        UpdateDeviceProperties(address, name, properties);
    }

    static std::string AddressFromPath(const std::string& object_path) {
        const std::size_t marker = object_path.rfind("/dev_");
        if (marker == std::string::npos) return std::string();
        std::string address = object_path.substr(marker + 5);
        for (std::size_t index = 0; index < address.size(); ++index) {
            if (address[index] == '_') address[index] = ':';
        }
        return linux_support::NormalizeAddress(address);
    }

    // Applies a later PropertiesChanged. BlueZ reuses the same device object
    // while it is in its cache, so an update keeps the device in this scan and
    // publishes a refreshed event instead of a duplicate Found.
    void UpdateDeviceProperties(const std::string& address, const std::string& name,
                                const BluezPropertyMap& properties) {
        std::shared_ptr<CallbackGate> gate;
        ScanCallback callback;
        DeviceInfo info;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!scanning_ || scan_.get() == nullptr) return;
            if (!name.empty()) scan_->names[address] = name;
            const std::map<std::string, DeviceInfo>::iterator found = scan_->devices.find(address);
            if (found == scan_->devices.end()) return;
            if (!name.empty() && found->second.name != name) {
                found->second.name = name;
                changed = true;
            }
            if (properties.has_rssi) {
                found->second.rssi = properties.rssi;
                changed = true;
            }
            if (properties.has_connectable) found->second.connectable = properties.connectable;
            if (properties.has_address_type && properties.address_type != AddressType::Unknown) {
                found->second.address_type = properties.address_type;
            }
            if (!changed) return;
            info = found->second;
            gate = scan_->gate;
            callback = callback_;
        }
        if (!gate || !callback) return;
        gate->Dispatch([callback, info]() { callback(info, PeripheralPtr(), ScanEvent::Updated); });
    }

    // Records an InterfacesAdded advertisement. A PropertiesChanged signal
    // only refreshes the name of a device this scan already reported.
    void UpdateDevice(const std::string& address, const std::string& name, const std::string& alias,
                      AddressType address_type, bool has_rssi, std::int16_t rssi, bool has_connectable,
                      bool connectable, const std::string& adapter_path) {
        std::shared_ptr<CallbackGate> gate;
        ScanCallback callback;
        DeviceInfo info;
        bool is_new = false;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!scanning_ || scan_.get() == nullptr) return;
            // A MAC-style Alias is BlueZ's unnamed placeholder. A real Alias
            // (the cached friendly name) is accepted when Name is absent.
            std::string resolved_name = name;
            if (resolved_name.empty() && !alias.empty() && !LooksLikeMacAddress(alias)) {
                resolved_name = alias;
            }
            const std::map<std::string, std::string>::const_iterator known = scan_->names.find(address);
            if (!resolved_name.empty()) {
                scan_->names[address] = resolved_name;
            } else if (known != scan_->names.end()) {
                resolved_name = known->second;
            }

            info.id = address;
            info.address = address;
            info.name = resolved_name;
            info.address_type = address_type;
            info.rssi = has_rssi ? rssi : 0;
            // BlueZ omits Connectable on many controllers. An unknown flag must
            // not hide a reachable device from the connect candidate list.
            info.connectable = !has_connectable || connectable;

            const std::map<std::string, DeviceInfo>::iterator found = scan_->devices.find(address);
            if (!adapter_path.empty()) scan_->adapter_paths[address] = adapter_path;
            if (found == scan_->devices.end()) {
                scan_->devices.insert(std::make_pair(address, info));
                scan_->order.push_back(address);
                is_new = true;
                changed = true;
            } else {
                // BlueZ re-emits InterfacesAdded whenever a cached device is
                // seen again. The baseline keeps the same Device wrapper and
                // reports whatever Name/RSSI the new advertisement carries.
                info.connectable = info.connectable || found->second.connectable;
                if (info.name.empty()) info.name = found->second.name;
                if (info.rssi == 0) info.rssi = found->second.rssi;
                changed = info.name != found->second.name || info.rssi != found->second.rssi;
                found->second.name = info.name;
                found->second.rssi = info.rssi;
                found->second.connectable = info.connectable;
                if (info.address_type != AddressType::Unknown) found->second.address_type = info.address_type;
            }
            gate = scan_->gate;
            callback = callback_;
        }
        if (!gate || !callback || !changed) return;
        const ScanEvent event = is_new ? ScanEvent::Found : ScanEvent::Updated;
        gate->Dispatch([callback, info, event]() { callback(info, PeripheralPtr(), event); });
    }

    static bool LooksLikeMacAddress(const std::string& value) {
        static const char kHex[] = "0123456789abcdefABCDEF";
        if (value.size() != 17) return false;
        for (std::size_t index = 0; index < value.size(); ++index) {
            if (index % 3 == 2) {
                if (value[index] != '-' && value[index] != ':') return false;
            } else if (std::strchr(kHex, value[index]) == nullptr) {
                return false;
            }
        }
        return true;
    }

    mutable std::mutex mutex_;
    std::shared_ptr<BluezBus> bus_;
    std::string path_;
    AdapterInfo info_;
    bool powered_;
    bool scanning_;
    bool running_;
    bool match_registered_;
    std::unique_ptr<ScanState> scan_;
    ScanCallback callback_;
    std::thread pump_;
};

class LinuxBackend final : public IBleBackend {
public:
    std::string Name() const override { return "linux"; }

    bool BluetoothAvailable(const OperationContext& context) override {
        context.Check();
        try {
            BluezBus bus;
            return !DiscoverAdapters(bus, context).empty();
        } catch (...) {
            return false;
        }
    }

    std::vector<AdapterPtr> Adapters(const OperationContext& context) override {
        context.Check();
        BluezBus bus;
        return DiscoverAdapters(bus, context);
    }

private:
    std::vector<AdapterPtr> DiscoverAdapters(BluezBus& bus, const OperationContext& context) {
        DBusMessage* request = NewMethodCall(kBluezService, "/", kObjectManagerInterface,
                                             "GetManagedObjects");
        DBusMessage* reply = nullptr;
        bus.Call(request, &reply, context.BoundedWaitMs(std::chrono::milliseconds(kCallTimeoutMs)));
        dbus_message_unref(request);
        if (reply == nullptr) return std::vector<AdapterPtr>();

        std::vector<BluezDeviceRecord> devices;
        std::vector<BluezAdapterRecord> adapters;
        DecodeManagedObjects(reply, &devices, &adapters);
        dbus_message_unref(reply);

        std::vector<AdapterPtr> result;
        for (std::size_t index = 0; index < adapters.size(); ++index) {
            AdapterInfo info;
            info.id = adapters[index].path;
            info.name = adapters[index].alias.empty() ? "Bluetooth adapter" : adapters[index].alias;
            info.address = adapters[index].address.empty() ? adapters[index].path : adapters[index].address;
            // Each adapter owns its own signal connection. A shared bus would
            // let one adapter replace another adapter's signal sink, silently
            // dropping scan events when two adapters are scanned in sequence.
            std::shared_ptr<BluezBus> adapter_bus(new BluezBus());
            std::shared_ptr<LinuxAdapter> adapter =
                std::make_shared<LinuxAdapter>(adapter_bus, adapters[index].path, info);
            adapter->SetPoweredFromCache(adapters[index].powered);
            result.push_back(adapter);
        }
        return result;
    }
};

}  // namespace

BackendPtr CreateLinuxBackend() { return std::make_shared<LinuxBackend>(); }

std::string BluezDevicePath(const std::string& adapter_path, const std::string& address) {
    std::string normalized = linux_support::NormalizeAddress(address);
    std::replace(normalized.begin(), normalized.end(), ':', '_');
    if (normalized.empty()) normalized = address;
    return adapter_path + "/dev_" + normalized;
}

} }  // namespace omnible::ble
