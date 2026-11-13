// Included after the production C API. Drives the real public C API with fake
// IBleBackend / IBleAdapter / IBlePeripheral implementations, so the same public
// contract is verified for every backend.
#pragma once

#include "CheckHarness.h"
#include "platform/CallbackGate.h"

#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace PublicPlatformRoutingChecks {
using namespace orb::ble;
// No chrono literals: they are a C++14 feature and this header is compiled at
// C++11 for the native backends. Durations are spelled out below.

class Peripheral final : public IBlePeripheral {
public:
    // DeviceInfo carries default member initializers, so it is not an aggregate
    // under C++11: the fake device fills it field by field.
    Peripheral() {
        info.id = "route-device";
        info.name = "route-test";
        info.address = "12:34:56:78:90:AB";
        info.address_type = AddressType::Public;
        info.rssi = -30;
        info.connectable = true;
    }
    DeviceInfo info;
    bool connected = false, fail_connect = false, fail_disconnect = false, fail_write = false;
    bool indications_only = false, emit_on_subscribe = true;
    int connects = 0, disconnects = 0, reads = 0, requests = 0, commands = 0, unsubscribes = 0;
    std::vector<SubscriptionMode> modes;
    ValueCallback callback;
    Bytes payload{0, 0xff, 0x80};
    ErrorCode read_error = ErrorCode::OperationFailed;
    bool fail_read = false;
    OperationContext last_context;

    DeviceInfo Info() const override { return info; }
    void Connect(const OperationContext& context) override {
        context.Check(); last_context = context; ++connects; connected = true;
        if (fail_connect) throw BleError(ErrorCode::OperationFailed, "partial connect");
    }
    void Disconnect() override {
        ++disconnects;
        if (fail_disconnect) throw BleError(ErrorCode::OperationFailed, "cleanup retry required");
        connected = false; callback = {};
    }
    bool IsConnected() const override { return connected; }
    std::vector<ServiceInfo> Services(const OperationContext& context) override {
        context.Check(); last_context = context;
        // CharacteristicInfo also carries default member initializers, so the
        // descriptor is assembled explicitly instead of by nested braces.
        CharacteristicInfo characteristic;
        characteristic.id.service_uuid = kFixedProtocolServiceUuid;
        characteristic.id.characteristic_uuid = kFixedProtocolCharacteristicUuid;
        characteristic.can_read = true;
        characteristic.can_write_request = true;
        characteristic.can_write_command = true;
        characteristic.can_notify = true;
        characteristic.can_indicate = true;
        ServiceInfo service;
        service.uuid = kFixedProtocolServiceUuid;
        service.characteristics.push_back(characteristic);
        return std::vector<ServiceInfo>(1, service);
    }
    std::uint16_t GetMtu(const OperationContext& context) override { context.Check(); return 247; }
    Bytes Read(const CharacteristicId& id, const OperationContext& context) override {
        context.Check(); last_context = context; ++reads;
        Require(id.service_uuid == kFixedProtocolServiceUuid && id.characteristic_uuid == kFixedProtocolCharacteristicUuid,
                "public read lost characteristic identity");
        if (fail_read) throw BleError(read_error, "injected backend read error");
        return payload;
    }
    void WriteRequest(const CharacteristicId&, const Bytes& bytes, const OperationContext& context) override {
        context.Check(); last_context = context; ++requests;
        Require(bytes == payload, "public request changed binary bytes");
        if (fail_write) throw BleError(ErrorCode::OperationFailed, "injected write error");
        if (callback) callback(payload);
    }
    void WriteCommand(const CharacteristicId&, const Bytes& bytes, const OperationContext& context) override {
        context.Check(); ++commands;
        Require(bytes == payload, "public command changed binary bytes");
        if (callback) callback(payload);
    }
    void Subscribe(const CharacteristicId&, SubscriptionMode mode, ValueCallback value,
                   const OperationContext& context) override {
        context.Check(); modes.push_back(mode);
        if (indications_only && mode == SubscriptionMode::Notification)
            throw BleError(ErrorCode::NotSupported, "indications only");
        callback = std::move(value);
        if (emit_on_subscribe) callback(payload);
    }
    void Unsubscribe(const CharacteristicId&) override { ++unsubscribes; callback = {}; }
};

class Adapter final : public IBleAdapter {
public:
    std::vector<PeripheralPtr> devices;
    bool scanning = false, fail_start = false;
    int starts = 0, stops = 0;
    ScanCallback callback;
    std::shared_ptr<CallbackGate> gate;
    AdapterInfo Info() const override { return {"route-adapter", "offline", "00:00:00:00:00:00"}; }
    bool IsPowered(const OperationContext&) override { return true; }
    void StartScan(ScanCallback value, const OperationContext& context) override {
        context.Check(); ++starts; scanning = true;
        gate = std::make_shared<CallbackGate>(); callback = std::move(value);
        if (fail_start) throw BleError(ErrorCode::OperationFailed, "partial scan startup");
        for (auto& p : devices) {
            gate->Dispatch([&] { callback(p->Info(), p, ScanEvent::Found); });
            gate->Dispatch([&] { callback(p->Info(), p, ScanEvent::Updated); });
        }
    }
    void StopScan() override { ++stops; if (gate) gate->Close(); scanning = false; }
    bool IsScanning() const override { return scanning; }
    std::vector<PeripheralPtr> ScanResults(const OperationContext& context) override { context.Check(); return devices; }
};

class Backend final : public IBleBackend {
public:
    bool available = true;
    std::vector<AdapterPtr> adapters;
    std::string Name() const override { return "offline-interface-fixture"; }
    bool BluetoothAvailable(const OperationContext& context) override { context.Check(); return available; }
    std::vector<AdapterPtr> Adapters(const OperationContext& context) override { context.Check(); return adapters; }
};

static void Run() {
    auto device = std::make_shared<Peripheral>();
    auto adapter = std::make_shared<Adapter>();
    adapter->devices = {device};
    auto backend = std::make_shared<Backend>();
    backend->adapters = {adapter};
    Session scanner;
    scanner.backend = backend;
    std::vector<OrbBleScanEventType> events;
    auto callback = [](const OrbBleDeviceInfo* info, OrbBleScanEventType event, void* context) {
        Require(std::string(info->device_name) == "route-test", "public scan lost metadata");
        static_cast<std::vector<OrbBleScanEventType>*>(context)->push_back(event);
    };
    size_t count = 0;
    Require(OrbBle_ScanDevicesRealtime(&scanner, 1, callback, &events, nullptr, &count) == ORBBLE_STATUS_OK,
            "public realtime scan bypassed backend interface");
    Require(count == 1 && events == std::vector<OrbBleScanEventType>{ORBBLE_SCAN_EVENT_FOUND, ORBBLE_SCAN_EVENT_UPDATED}
            && adapter->starts == 1 && !adapter->scanning, "scan events/stop lost during routing");
    adapter->gate->Dispatch([&] { callback(nullptr, ORBBLE_SCAN_EVENT_FOUND, &events); });
    Require(events.size() == 2, "scan callback delivered after stop");

    auto* snapshot = new ScanSnapshotHandle{std::make_shared<ScanSnapshot>()};
    snapshot->snapshot->discovered = scanner.recent_scan_results;
    snapshot->snapshot->leased.resize(1, false);
    Session session;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    {
        // The enclosing budget reaches the backend unchanged: the public call must
        // not restart the operation's deadline at the interface boundary.
        ScopedOperationBudget budget(deadline);
        Require(OrbBle_ConnectFromScanSnapshot(&session, snapshot, 0) == ORBBLE_STATUS_OK,
                "snapshot connect bypassed peripheral interface");
    }
    Require(device->connects == 1 && device->last_context.deadline == deadline, "connect restarted its operation budget");
    OrbBle_DestroyScanSnapshot(snapshot);
    uint16_t mtu = 0;
    Require(OrbBle_GetMtu(&session, &mtu) == ORBBLE_STATUS_OK && mtu == 247, "MTU bypassed interface");
    count = 0;
    Require(OrbBle_ListCharacteristics(&session, nullptr, &count) == ORBBLE_STATUS_OK && count == 1,
            "service enumeration bypassed interface");
    auto read = [&] {
        uint8_t* output = nullptr; size_t size = 0;
        const auto status = OrbBle_Read(&session, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid, &output, &size);
        if (status == ORBBLE_STATUS_OK) Require(Bytes(output, output + size) == device->payload, "binary read changed");
        else Require(!output && size == 0, "failed read returned owned memory");
        OrbBle_FreeMemory(output);
        return status;
    };
    Require(read() == ORBBLE_STATUS_OK, "connected device died after public snapshot destruction");
    for (const auto entry : std::vector<std::pair<ErrorCode, OrbBleStatus>>{
            {ErrorCode::DeviceNotFound, ORBBLE_STATUS_DEVICE_NOT_FOUND},
            {ErrorCode::NotConnected, ORBBLE_STATUS_NOT_CONNECTED},
            {ErrorCode::Timeout, ORBBLE_STATUS_TIMEOUT},
            {ErrorCode::OperationFailed, ORBBLE_STATUS_OPERATION_FAILED}}) {
        device->fail_read = true; device->read_error = entry.first;
        Require(read() == entry.second, "backend error mapped to wrong public status");
    }
    device->fail_read = false;
    Require(OrbBle_WriteRequest(&session, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid,
                device->payload.data(), device->payload.size()) == ORBBLE_STATUS_OK, "request bypassed interface");
    Require(OrbBle_WriteCommand(&session, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid,
                device->payload.data(), device->payload.size()) == ORBBLE_STATUS_OK, "command bypassed interface");

    uint8_t* notification = nullptr; size_t notification_size = 0;
    device->indications_only = true;
    Require(OrbBle_WaitForNotification(&session, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid,
                100, &notification, &notification_size) == ORBBLE_STATUS_OK, "notification did not fall back to indication");
    Require(Bytes(notification, notification + notification_size) == device->payload && device->unsubscribes == 1
            && device->modes == std::vector<SubscriptionMode>{SubscriptionMode::Notification, SubscriptionMode::Indication},
            "subscription mode, data or cleanup lost");
    OrbBle_FreeMemory(notification);
    device->emit_on_subscribe = false;
    Require(OrbBle_WriteRequestAndWaitForNotification(&session, kFixedProtocolServiceUuid,
                kFixedProtocolCharacteristicUuid, device->payload.data(), device->payload.size(),
                kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid, 100, &notification,
                &notification_size) == ORBBLE_STATUS_OK, "write/notification lost interface callback");
    OrbBle_FreeMemory(notification);
    device->fail_write = true;
    Require(OrbBle_WriteRequestAndWaitForNotification(&session, kFixedProtocolServiceUuid,
                kFixedProtocolCharacteristicUuid, device->payload.data(), device->payload.size(),
                kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid, 100, &notification,
                &notification_size) == ORBBLE_STATUS_OPERATION_FAILED && !notification && notification_size == 0
                && device->unsubscribes == 3 && !device->callback, "write failure leaked a subscription");
    device->fail_write = false;
    device->fail_disconnect = true;
    Require(OrbBle_Disconnect(&session) == ORBBLE_STATUS_OPERATION_FAILED && !g_snapshot_active_addresses.empty(),
            "failed cleanup released the device lease");
    device->fail_disconnect = false;
    Require(OrbBle_Disconnect(&session) == ORBBLE_STATUS_OK && g_snapshot_active_addresses.empty(),
            "explicit cleanup retry failed");
    device->fail_connect = true;
    Require(OrbBle_ConnectByName(&scanner, "route-test", 1) == ORBBLE_STATUS_OPERATION_FAILED && !device->connected,
            "partial connection did not clean up through the interface");
    device->fail_connect = false;
    backend->available = false;
    Require(OrbBle_ScanDevices(&scanner, 1, nullptr, &count) == ORBBLE_STATUS_BLUETOOTH_UNAVAILABLE && count == 0,
            "Bluetooth availability mapping failed");
    backend->available = true; backend->adapters.clear();
    Require(OrbBle_ScanDevices(&scanner, 1, nullptr, &count) == ORBBLE_STATUS_ADAPTER_NOT_FOUND, "adapter mapping failed");
    backend->adapters = {adapter}; adapter->fail_start = true;
    Require(OrbBle_ScanDevices(&scanner, 1, nullptr, &count) == ORBBLE_STATUS_OPERATION_FAILED && !adapter->scanning,
            "partial scan startup did not stop");
    adapter->fail_start = false;
    {
        // A short enclosing budget must cut a much longer scan short, and stopping
        // the scan still has to happen through the interface.
        ScopedOperationBudget budget(std::chrono::steady_clock::now() + std::chrono::milliseconds(30));
        const auto started = std::chrono::steady_clock::now();
        Require(OrbBle_ScanDevices(&scanner, 1000, nullptr, &count) == ORBBLE_STATUS_TIMEOUT && !adapter->scanning
                && std::chrono::steady_clock::now() - started < std::chrono::milliseconds(500), "scan ignored enclosing absolute deadline");
    }
    Require(g_snapshot_active_addresses.empty(), "routing checks leaked address leases");
    std::cout << "PASS public C API with interface-only backend: scan, connection, ownership, GATT, indication, errors and cleanup"
              << std::endl;
}
}  // namespace PublicPlatformRoutingChecks
