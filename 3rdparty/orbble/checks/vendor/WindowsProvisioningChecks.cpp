// Compile the real C API into this offline executable so controlled peripherals
// exercise the production batch, polling, lease and deadline paths.
#include "../../src/bindings/c/OrbBleApi.cpp"
#include "PeripheralWindows.h"
#include "AdapterWindows.h"
#include "platform/vendor/LegacyAccess.h"
#include "platform/CallbackGate.h"
#include "BuilderBase.h"
#include "MtaManager.h"
#include "ServiceBase.h"
#include "CharacteristicBase.h"
#include "../session/CheckHarness.h"
#include <deque>
#include <iostream>

using namespace std::chrono_literals;

struct Metrics {
    std::atomic<int> active{0}, maximum{0};
    void enter() {
        const int n = ++active;
        int old = maximum;
        while (old < n && !maximum.compare_exchange_weak(old, n)) {}
    }
};

class ControlledPeripheral : public OrbBle::PeripheralBase {
public:
    std::string mac;
    bool connected = false, fail_write = false, fail_cleanup = false;
    int connect_delay_ms = 0;
    int write_delay_ms = 0, read_delay_ms = 0;
    int wifi_response_delay_ms = 0;
    bool fail_connect = false;
    int signal = -50;
    std::string command;
    std::deque<OrbBle::ByteArray> ip_frames;
    OrbBle::ByteArray repeat_frame;
    Metrics* metrics = nullptr;
    Metrics* connecting_metrics = nullptr;
    std::vector<std::string>* query_order = nullptr;
    std::chrono::steady_clock::time_point accepted{}, wifi_response_at{}, queried{}, connect_finished{}, disconnected_at{};
    std::vector<std::chrono::steady_clock::time_point> query_starts, query_completions;
    unsigned queries = 0;

    explicit ControlledPeripheral(std::string address) : mac(std::move(address)) {}
    void* underlying() const override { return nullptr; }
    std::string identifier() override { return "same-name"; }
    OrbBle::BluetoothAddress address() override { return mac; }
    OrbBle::BluetoothAddressType address_type() override { return OrbBle::BluetoothAddressType::PUBLIC; }
    int16_t rssi() override { return static_cast<int16_t>(signal); }
    int16_t tx_power() override { return 0; }
    uint16_t mtu() override { return 23; }
    void connect() override {
        struct ConnectCount {
            Metrics* metrics;
            explicit ConnectCount(Metrics* m) : metrics(m) { if (metrics) metrics->enter(); }
            ~ConnectCount() { if (metrics) --metrics->active; }
        } count(connecting_metrics);
        std::this_thread::sleep_for(std::chrono::milliseconds(connect_delay_ms));
        connect_finished = std::chrono::steady_clock::now();
        if (fail_connect) throw OrbBle::Exception::OperationFailed("controlled connect failure");
        connected = true;
        if (metrics) metrics->enter();
    }
    void disconnect() override {
        if (connected && metrics) --metrics->active;
        connected = false;
        disconnected_at = std::chrono::steady_clock::now();
        if (fail_cleanup) throw OrbBle::Exception::OperationFailed("controlled cleanup failure");
    }
    bool is_connected() override { return connected; }
    bool is_connectable() override { return true; }
    bool is_paired() override { return false; }
    void unpair() override {}
    std::vector<std::shared_ptr<OrbBle::ServiceBase>> available_services() override {
        std::vector<std::shared_ptr<OrbBle::CharacteristicBase>> chars;
        chars.push_back(std::make_shared<OrbBle::CharacteristicBase>(kFixedProtocolCharacteristicUuid,
            std::vector<std::shared_ptr<OrbBle::DescriptorBase>>{}, true, true, false, false, false));
        return {std::make_shared<OrbBle::ServiceBase>(kFixedProtocolServiceUuid, chars)};
    }
    std::vector<std::shared_ptr<OrbBle::ServiceBase>> advertised_services() override { return {}; }
    std::map<uint16_t, OrbBle::ByteArray> manufacturer_data() override { return {}; }
    OrbBle::ByteArray read(const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&) override {
        std::this_thread::sleep_for(std::chrono::milliseconds(read_delay_ms));
        if (command == "A001") {
            std::this_thread::sleep_for(std::chrono::milliseconds(wifi_response_delay_ms));
            wifi_response_at = std::chrono::steady_clock::now();
            return Frame("A001", '0', "accepted");
        }
        if (command == "A002") {
            query_completions.push_back(std::chrono::steady_clock::now());
            if (!ip_frames.empty()) { auto frame = ip_frames.front(); ip_frames.pop_front(); return frame; }
            return repeat_frame.empty() ? Frame("A002", '0', "192.168.1.100") : repeat_frame;
        }
        return {};
    }
    void write_request(const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&,
                       const OrbBle::ByteArray& data) override {
        if (fail_write) throw OrbBle::Exception::OperationFailed("controlled I/O failure");
        std::this_thread::sleep_for(std::chrono::milliseconds(write_delay_ms));
        command.assign(reinterpret_cast<const char*>(data.data()), 4);
        if (command == "A001") {
            Require(data.size() == 68, "A001 wire length changed");
            Require(std::string(reinterpret_cast<const char*>(data.data() + 4), 9) == "test-wifi", "A001 SSID corrupted");
            Require(std::string(reinterpret_cast<const char*>(data.data() + 36), 9) == "test-pass", "A001 password corrupted");
            for (size_t i = 13; i < 36; ++i) Require(data[i] == 0, "SSID padding corrupted");
            for (size_t i = 45; i < 68; ++i) Require(data[i] == 0, "password padding corrupted");
            accepted = std::chrono::steady_clock::now();
        } else {
            Require(command == "A002" && data.size() == 4, "A002 wire request changed");
            ++queries;
            query_starts.push_back(std::chrono::steady_clock::now());
            if (query_order) query_order->push_back(mac);
            if (queried == std::chrono::steady_clock::time_point{}) queried = std::chrono::steady_clock::now();
        }
    }
    void write_command(const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&, const OrbBle::ByteArray&) override {}
    void notify(const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&, std::function<void(OrbBle::ByteArray)>) override {}
    void indicate(const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&, std::function<void(OrbBle::ByteArray)>) override {}
    void unsubscribe(const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&) override {}
    OrbBle::ByteArray read(const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&) override { return {}; }
    void write(const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&, const OrbBle::BluetoothUUID&, const OrbBle::ByteArray&) override {}
    void set_callback_on_connected(std::function<void()>) override {}
    void set_callback_on_disconnected(std::function<void()>) override {}
    static OrbBle::ByteArray Frame(const char* id, char result, const std::string& text) {
        std::vector<uint8_t> frame(std::string(id) == "A001" ? kWifiConfigResponseLength : kRequestIpResponseLength, 0);
        std::memcpy(frame.data(), id, 4);
        frame[4] = result;
        std::memcpy(frame.data() + 5, text.data(), std::min(text.size(), frame.size() - 5));
        return OrbBle::ByteArray(frame.data(), frame.size());
    }
};

class ControlledFacade : public OrbBle::Peripheral {
public:
    explicit ControlledFacade(std::shared_ptr<OrbBle::PeripheralBase> backend) { internal_ = std::move(backend); }
};

#include "PublicPlatformRoutingChecks.h"

static DiscoveredPeripheral Entry(const std::shared_ptr<ControlledPeripheral>& p) {
    return {ApiAdapter(), ApiPeripheral(orb::ble::WrapVendorPeripheral(ControlledFacade(p)))};
}

static ScanSnapshotHandle Snapshot(const std::vector<std::shared_ptr<ControlledPeripheral>>& devices) {
    ScanSnapshotHandle handle{std::make_shared<ScanSnapshot>()};
    for (auto& device : devices) handle.snapshot->discovered.push_back(Entry(device));
    handle.snapshot->leased.resize(devices.size(), false);
    return handle;
}

struct BatchCollector {
    std::mutex mutex;
    std::vector<OrbBleBatchProvisionResult> terminal;
    std::vector<std::shared_ptr<ControlledPeripheral>> devices;
    static void Callback(const OrbBleBatchProvisionResult* result, void* context) {
        auto& self = *static_cast<BatchCollector*>(context);
        if (result->state != ORBBLE_BATCH_PROVISION_SUCCEEDED && result->state != ORBBLE_BATCH_PROVISION_FAILED) return;
        Require(!self.devices[result->device_index]->connected, "terminal callback preceded disconnect");
        std::lock_guard<std::mutex> guard(self.mutex);
        self.terminal.push_back(*result);
    }
};

static void BatchQueuedConcurrency() {
    Metrics metrics, connecting_metrics;
    BatchCollector collector;
    for (int i = 0; i < 6; ++i) {
        auto p = std::make_shared<ControlledPeripheral>("00:00:00:00:00:0" + std::to_string(i));
        p->metrics = &metrics;
        p->connecting_metrics = &connecting_metrics;
        p->connect_delay_ms = 50;
        collector.devices.push_back(p);
    }
    auto snapshot = Snapshot(collector.devices);
    const size_t indices[] = {0, 1, 2, 3, 4, 5};
    collector.devices.back()->wifi_response_delay_ms = 150;
    std::vector<OrbBleBatchProvisionResult> results(std::size(indices));
    size_t result_count = results.size();
    OrbBleBatchProvisionRequest request{};
    request.device_indices = indices;
    request.device_count = std::size(indices);
    request.ssid = "test-wifi";
    request.password = "test-pass";
    Require(OrbBle_ProvisionWifiBatch(&snapshot, &request, results.data(), &result_count,
                BatchCollector::Callback, &collector) == ORBBLE_STATUS_OK, "controlled batch failed");
    Require(connecting_metrics.maximum <= static_cast<int>(kBatchMaxWorkers) && connecting_metrics.active == 0, "connection setup limit violated");
    Require(metrics.maximum == 6 && metrics.active == 0, "accepted links not retained for the global IP phase");
    auto all_configured_at = std::chrono::steady_clock::time_point{};
    for (const auto& device : collector.devices) all_configured_at = std::max(all_configured_at, device->wifi_response_at);
    for (const auto& device : collector.devices) {
        Require(device->queried >= all_configured_at, "A002 started before every A001 completed");
        Require(device->queried - device->wifi_response_at >= 2900ms, "A002 skipped the device settle delay");
    }
    Require(collector.terminal.size() == 6, "terminal callbacks lost or duplicated");
    std::set<size_t> completed;
    for (auto& result : collector.terminal) {
        Require(result.state == ORBBLE_BATCH_PROVISION_SUCCEEDED && result.status == ORBBLE_STATUS_OK && result.ip[0], "invalid success result");
        completed.insert(result.device_index);
    }
    Require(completed.size() == 6, "duplicate device terminal result");
    Require(result_count == 6, "out_result_count did not report every device");
    for (size_t i = 0; i < result_count; ++i) {
        Require(results[i].device_index == indices[i] && results[i].state == ORBBLE_BATCH_PROVISION_SUCCEEDED &&
                results[i].status == ORBBLE_STATUS_OK && results[i].ip[0], "out_results entry invalid or out of order");
    }
    for (bool lease : snapshot.snapshot->leased) Require(!lease, "snapshot lease leaked");
    Require(g_snapshot_active_addresses.empty(), "address lease leaked");
    std::cout << "PASS 6 devices queue onto " << kBatchMaxWorkers << " workers, connecting_max=" << connecting_metrics.maximum
              << ", retained_links_max=" << metrics.maximum << ", out_results in selection order" << std::endl;
}

static void BatchPhaseBarrier() {
    BatchCollector collector;
    auto slow = std::make_shared<ControlledPeripheral>("00:00:00:00:01:00");
    slow->connect_delay_ms = 5000;
    slow->fail_connect = true;
    auto healthy = std::make_shared<ControlledPeripheral>("00:00:00:00:01:01");
    auto next = std::make_shared<ControlledPeripheral>("00:00:00:00:01:02");
    collector.devices = {slow, healthy, next};
    for (int i = 3; i < 6; ++i) collector.devices.push_back(std::make_shared<ControlledPeripheral>("00:00:00:00:01:0" + std::to_string(i)));
    auto snapshot = Snapshot(collector.devices);
    const size_t indices[] = {0, 1, 2, 3, 4, 5};
    std::vector<OrbBleBatchProvisionResult> results(std::size(indices));
    size_t result_count = results.size();
    OrbBleBatchProvisionRequest request{};
    request.device_indices = indices;
    request.device_count = std::size(indices);
    request.ssid = "test-wifi";
    request.password = "test-pass";
    Require(OrbBle_ProvisionWifiBatch(&snapshot, &request, results.data(), &result_count,
                BatchCollector::Callback, &collector) == ORBBLE_STATUS_OPERATION_FAILED, "failed batch returned OK");
    Require(result_count == 6 && results[0].state == ORBBLE_BATCH_PROVISION_FAILED && results[1].state == ORBBLE_BATCH_PROVISION_SUCCEEDED,
            "out_results did not capture every terminal state");
    Require(healthy->accepted < slow->connect_finished, "A001 did not follow its own connection immediately");
    Require(next->accepted < slow->connect_finished, "free setup worker waited for the slow connection");
    Require(healthy->queried >= slow->connect_finished, "A002 started before all setup tasks finished");
    Require(next->queried >= slow->connect_finished, "later device skipped the global setup barrier");
    // An aborted retry adds one rescan window (~1.5 s) after the final connect
    // attempt before the worker exits. A repeated 3 s settle delay would stack
    // on top of that tail and still fail this bound, so 1 s stays too tight to
    // cover the scan window itself.
    Require(healthy->queried - slow->connect_finished < 3000ms, "3 s settle delay was repeated after the barrier");
    Require(collector.terminal.size() == 6, "barrier batch lost a result");
    for (auto& result : collector.terminal) if (result.device_index != 0)
        Require(result.ip_elapsed_ms < 1500 && result.status == ORBBLE_STATUS_OK, "setup barrier consumed IP wait budget");
    for (auto& result : collector.terminal) if (result.state == ORBBLE_BATCH_PROVISION_FAILED)
        Require(result.status != ORBBLE_STATUS_OK && result.reason[0], "FAILED/OK result emitted");
    for (bool lease : snapshot.snapshot->leased) Require(!lease, "barrier batch leaked a snapshot lease");
    Require(g_snapshot_active_addresses.empty(), "barrier batch leaked an address lease");
    std::cout << "PASS immediate A001, setup/A001 barrier and IP budget starting after the barrier" << std::endl;
}

static void IndependentDevicePolling() {
    for (int run = 0; run < 2; ++run) {
        BatchCollector collector;
        auto slow = std::make_shared<ControlledPeripheral>("00:00:00:00:05:00");
        slow->connect_delay_ms = 5000;
        slow->fail_connect = true;
        auto healthy = std::make_shared<ControlledPeripheral>("00:00:00:00:05:01");
        collector.devices = {slow, healthy};
        auto snapshot = Snapshot(collector.devices);
        const size_t indices[] = {0, 1};
        std::vector<OrbBleBatchProvisionResult> results(std::size(indices));
        size_t result_count = results.size();
        OrbBleBatchProvisionRequest request{};
        request.device_indices = indices;
        request.device_count = std::size(indices);
        request.ssid = "test-wifi";
        request.password = "test-pass";
        Require(OrbBle_ProvisionWifiBatch(&snapshot, &request, results.data(), &result_count,
                    BatchCollector::Callback, &collector) == ORBBLE_STATUS_OPERATION_FAILED, "independent failed batch returned OK");
        Require(healthy->queried < slow->connect_finished, "independent A002 waited for another device's setup");
        Require(healthy->disconnected_at < slow->connect_finished, "independent device did not finish before slow setup");
        Require(healthy->queried - healthy->wifi_response_at >= 2900ms, "independent polling skipped settle delay");
        Require(collector.terminal.size() == 2 && collector.terminal.front().device_index == 1 &&
                collector.terminal.front().status == ORBBLE_STATUS_OK, "independent healthy device did not report success first");
        Require(result_count == 2 && results[0].state == ORBBLE_BATCH_PROVISION_FAILED &&
                results[1].state == ORBBLE_BATCH_PROVISION_SUCCEEDED, "independent out_results invalid");
        for (bool lease : snapshot.snapshot->leased) Require(!lease, "independent batch leaked a snapshot lease");
        Require(g_snapshot_active_addresses.empty(), "independent batch leaked an address lease");
        std::cout << "PASS independent polling before slow setup ends, devices=2, workers=" << kBatchMaxWorkers << std::endl;
    }

    BatchCollector collector;
    auto slow_ip = std::make_shared<ControlledPeripheral>("00:00:00:00:05:02");
    for (int i = 0; i < 3; ++i) slow_ip->ip_frames.push_back(ControlledPeripheral::Frame("A002", '2', "joining"));
    auto healthy = std::make_shared<ControlledPeripheral>("00:00:00:00:05:03");
    collector.devices = {slow_ip, healthy};
    auto snapshot = Snapshot(collector.devices);
    const size_t indices[] = {0, 1};
    std::vector<OrbBleBatchProvisionResult> results(std::size(indices));
    size_t result_count = results.size();
    OrbBleBatchProvisionRequest request{};
    request.device_indices = indices;
    request.device_count = std::size(indices);
    request.ssid = "test-wifi";
    request.password = "test-pass";
    Require(OrbBle_ProvisionWifiBatch(&snapshot, &request, results.data(), &result_count,
                BatchCollector::Callback, &collector) == ORBBLE_STATUS_OK, "independent slow IP batch failed");
    Require(slow_ip->queries == 4 && healthy->queries == 1 && healthy->disconnected_at < slow_ip->disconnected_at,
            "independent healthy IP polling waited for slow IP polling");
    Require(collector.terminal.size() == 2 && collector.terminal.front().device_index == 1,
            "independent IP completion order incorrect");
    std::cout << "PASS independent IP loops; healthy device finishes before a device still joining" << std::endl;
}

static void RoundRobinPolling() {
    BatchCollector collector;
    std::vector<std::string> order;
    for (int i = 0; i < 6; ++i) {
        auto device = std::make_shared<ControlledPeripheral>("00:00:00:00:04:0" + std::to_string(i));
        device->query_order = &order;
        collector.devices.push_back(device);
    }
    auto slow = collector.devices[2];
    slow->read_delay_ms = 50;
    slow->ip_frames.push_back(ControlledPeripheral::Frame("A002", '2', "joining"));
    slow->ip_frames.push_back(ControlledPeripheral::Frame("A002", '2', "joining"));
    auto snapshot = Snapshot(collector.devices);
    const size_t indices[] = {2, 0, 1, 3, 4, 5};
    std::vector<OrbBleBatchProvisionResult> results(std::size(indices));
    size_t result_count = results.size();
    OrbBleBatchProvisionRequest request{};
    request.device_indices = indices;
    request.device_count = std::size(indices);
    request.ssid = "test-wifi";
    request.password = "test-pass";
    Require(OrbBle_ProvisionWifiBatch(&snapshot, &request, results.data(), &result_count,
                BatchCollector::Callback, &collector) == ORBBLE_STATUS_OK, "round-robin batch failed");
    Require(order.size() == 8, "unexpected A002 request count");
    Require(order[0] == slow->mac && order[1] == collector.devices[0]->mac && order[2] == collector.devices[1]->mac,
            "IP polling exhausted first device before visiting the others");
    Require(order[3] == collector.devices[3]->mac && order[4] == collector.devices[4]->mac &&
            order[5] == collector.devices[5]->mac, "round-robin skipped a later selected device");
    Require(order[6] == slow->mac && order[7] == slow->mac, "unfinished device not revisited next round");
    Require(collector.devices[0]->query_starts.front() - slow->query_completions.front() >= 100ms,
            "first device switch skipped the 100 ms gap after the response");
    Require(collector.devices[1]->query_starts.front() - collector.devices[0]->query_completions.front() >= 100ms,
            "next device switch skipped the 100 ms gap");
    Require(slow->query_starts[1] - collector.devices[5]->query_completions.front() >= 100ms,
            "device switch across rounds skipped the 100 ms gap");
    Require(collector.terminal.size() == 6 && collector.terminal.back().device_index == 2,
            "ready devices waited for the slow device's terminal result");
    Require(result_count == 6 && results[0].device_index == 2 && results[2].device_index == 1,
            "out_results not in selection order");
    std::cout << "PASS A002 order 2,0,1,3,4,5,2,2 with 100 ms device switch gaps; ready devices finish before slow device, workers=" << kBatchMaxWorkers << std::endl;
}

static void PollingOutcomes() {
    auto p = std::make_shared<ControlledPeripheral>("00:00:00:00:02:00");
    Session session;
    session.peripheral = ApiPeripheral(orb::ble::WrapVendorPeripheral(ControlledFacade(p)));
    p->connected = true;
    auto poll = [&](int window_ms = 3500) {
        OrbBleBatchProvisionResult result{};
        const auto outcome = PollBatchDeviceIp(&session, result, 0, window_ms, std::chrono::steady_clock::now() - 3000ms);
        Require(outcome.status != ORBBLE_STATUS_OK || result.ip[0], "empty IP success");
        return outcome;
    };
    p->repeat_frame = ControlledPeripheral::Frame("A002", '2', "joining");
    auto outcome = poll(3100);
    Require(outcome.status == ORBBLE_STATUS_TIMEOUT && outcome.has_device_result && outcome.response.result == 2, "provisioning timeout mapping");
    p->repeat_frame = ControlledPeripheral::Frame("A002", '3', "device failure");
    outcome = poll();
    Require(outcome.status == ORBBLE_STATUS_REMOTE_ERROR && outcome.reason == "device failure", "remote failure discarded");
    p->connected = false;
    Require(poll().status == ORBBLE_STATUS_NOT_CONNECTED, "disconnection status mapping");
    p->connected = true;
    p->repeat_frame = OrbBle::ByteArray("bad");
    Require(poll().status == ORBBLE_STATUS_PROTOCOL_ERROR, "malformed frames were retried until timeout");
    p->repeat_frame = ControlledPeripheral::Frame("A002", '0', "");
    Require(poll().status == ORBBLE_STATUS_PROTOCOL_ERROR, "empty IP accepted");
    p->repeat_frame = ControlledPeripheral::Frame("A002", '0', "192.168.1.101");
    p->ip_frames.push_back(ControlledPeripheral::Frame("A001", '0', "accepted"));
    Require(poll().status == ORBBLE_STATUS_OK, "stale A001 accepted did not recover");
    p->ip_frames.push_back(ControlledPeripheral::Frame("A001", '1', "old failure"));
    Require(poll().status == ORBBLE_STATUS_OK, "A002 did not resolve ambiguous A001 failure");
    p->repeat_frame = ControlledPeripheral::Frame("A001", '1', "unattributed failure");
    outcome = poll();
    Require(outcome.status == ORBBLE_STATUS_PROTOCOL_ERROR && outcome.has_unattributed_wifi_failure &&
            std::string(outcome.wifi_failure.reason) == "unattributed failure", "unattributed A001 failure lost");
    p->fail_write = true;
    Require(poll().status == ORBBLE_STATUS_OPERATION_FAILED, "persistent I/O failure mapping");
    p->fail_write = false;
    p->repeat_frame = ControlledPeripheral::Frame("A002", '0', "192.168.1.101");
    OrbBleBatchProvisionResult barrier_result{};
    const auto barrier_outcome = PollBatchDeviceIp(&session, barrier_result, 0, 100,
        std::chrono::steady_clock::now() - 40s, std::chrono::steady_clock::now());
    Require(barrier_outcome.status == ORBBLE_STATUS_OK, "long setup phase expired healthy IP budget");
    p->repeat_frame = ControlledPeripheral::Frame("A002", '0', "192.168.1.101");
    p->write_delay_ms = 25;
    OrbBleIpResponse response{};
    Require(OrbBle_RequestIp(&session, 10, &response) == ORBBLE_STATUS_TIMEOUT,
            "write time excluded from request deadline");
    p->write_delay_ms = 0;
    p->read_delay_ms = 25;
    Require(OrbBle_RequestIp(&session, 10, &response) == ORBBLE_STATUS_TIMEOUT,
            "read result accepted after request deadline");
    p->read_delay_ms = 0;
    std::cout << "PASS IP timeout, remote failure, disconnect, malformed, stale A001 and I/O outcomes" << std::endl;
}

static void PollingQueryCutoff() {
    auto p = std::make_shared<ControlledPeripheral>("00:00:00:00:02:01");
    Session session;
    session.peripheral = ApiPeripheral(orb::ble::WrapVendorPeripheral(ControlledFacade(p)));
    p->connected = true;
    auto poll = [&]() {
        OrbBleBatchProvisionResult result{};
        const auto started = std::chrono::steady_clock::now() -
            std::chrono::milliseconds(kDefaultBatchIpWaitTimeoutMs) + 100ms;
        return PollBatchDeviceIp(&session, result, 0, kDefaultBatchIpWaitTimeoutMs, started, started);
    };
    for (bool delayed_write : {true, false}) {
        p->write_delay_ms = delayed_write ? 200 : 0;
        p->read_delay_ms = delayed_write ? 0 : 200;
        p->repeat_frame = ControlledPeripheral::Frame("A002", '0', "192.168.1.102");
        auto outcome = poll();
        Require(outcome.status == ORBBLE_STATUS_OK && outcome.has_device_result &&
                std::string(outcome.response.ip) == "192.168.1.102",
                "IP query crossing the batch cutoff lost its success result");

        p->repeat_frame = ControlledPeripheral::Frame("A002", '2', "joining");
        const auto queries_before = p->queries;
        outcome = poll();
        Require(outcome.status == ORBBLE_STATUS_TIMEOUT && outcome.has_device_result &&
                outcome.response.result == ORBBLE_IP_RESULT_CONFIGURING,
                "last provisioning response was interrupted by the batch cutoff");
        Require(p->queries == queries_before + 1, "another IP query started after the batch cutoff");

        p->repeat_frame = ControlledPeripheral::Frame("A002", '3', "device failure");
        outcome = poll();
        Require(outcome.status == ORBBLE_STATUS_REMOTE_ERROR && outcome.reason == "device failure",
                "last device failure was replaced by a batch timeout");
    }
    p->write_delay_ms = p->read_delay_ms = 0;
    const auto queries_before = p->queries;
    const auto expired = std::chrono::steady_clock::now() -
        std::chrono::milliseconds(kDefaultBatchIpWaitTimeoutMs) - 1ms;
    OrbBleBatchProvisionResult result{};
    const auto outcome = PollBatchDeviceIp(&session, result, 0, kDefaultBatchIpWaitTimeoutMs, expired, expired);
    Require(outcome.status == ORBBLE_STATUS_TIMEOUT && p->queries == queries_before,
            "expired batch window started an IP query");
    std::cout << "PASS IP query cutoff: complete in-flight write/read, preserve results, stop new queries" << std::endl;
}

static void PartialRefreshAndLeases() {
    auto old_a = std::make_shared<ControlledPeripheral>("00:00:00:00:03:00");
    auto old_b = std::make_shared<ControlledPeripheral>("00:00:00:00:03:01");
    auto fresh_a = std::make_shared<ControlledPeripheral>(old_a->mac);
    fresh_a->signal = -20;
    auto snapshot = Snapshot({old_a, old_b});
    size_t missing = 0;
    Require(MergeSnapshotEntries(*snapshot.snapshot, {Entry(fresh_a)}, &missing) == 1 && missing == 1, "partial merge rejected healthy device");
    Require(snapshot.snapshot->discovered[0].peripheral.rssi() == -20 && snapshot.snapshot->missing_scans[1] == 1,
            "fresh data or missing tracking lost");
    snapshot.snapshot->leased[0] = true;
    Require(MergeSnapshotEntries(*snapshot.snapshot, {Entry(old_a)}, &missing) == 0, "leased backend replaced");
    snapshot.snapshot->leased[0] = false;
    Session first, second;
    auto other = Snapshot({fresh_a});
    Require(OrbBle_ConnectFromScanSnapshot(&first, &snapshot, 0) == ORBBLE_STATUS_OK, "first lease failed");
    Require(OrbBle_ConnectFromScanSnapshot(&second, &other, 0) == ORBBLE_STATUS_OPERATION_FAILED,
            "same address leased across snapshots");
    Require(first.peripheral.is_connected(), "rejected lease disconnected existing session");
    OrbBle_Disconnect(&first);
    Require(OrbBle_ConnectFromScanSnapshot(&second, &other, 0) == ORBBLE_STATUS_OK, "released address could not be reused");
    OrbBle_Disconnect(&second);
    Require(g_snapshot_active_addresses.empty(), "cross-snapshot lease leaked");
    std::cout << "PASS partial refresh, stable indices, same-name devices and address leases" << std::endl;
}

namespace OrbBle {
struct PendingInfo : winrt::implements<PendingInfo, winrt::Windows::Foundation::IAsyncInfo> {
    winrt::Windows::Foundation::AsyncStatus state = winrt::Windows::Foundation::AsyncStatus::Started;
    uint32_t Id() { return 1; }
    auto Status() { return state; }
    winrt::hresult ErrorCode() { return winrt::hresult{0}; }
    void Cancel() {}  // Simulate native cancellation not yet acknowledged.
    void Close() {}
};

struct LateAsync : winrt::implements<LateAsync,
        winrt::Windows::Foundation::IAsyncOperation<uint32_t>, winrt::Windows::Foundation::IAsyncInfo> {
    using StatusType = winrt::Windows::Foundation::AsyncStatus;
    using Handler = winrt::Windows::Foundation::AsyncOperationCompletedHandler<uint32_t>;
    std::mutex mutex;
    Handler handler{nullptr};
    StatusType state = StatusType::Started;
    bool cancelled = false;
    uint32_t Id() { return 2; }
    StatusType Status() { std::lock_guard<std::mutex> guard(mutex); return state; }
    winrt::hresult ErrorCode() { return winrt::hresult{0}; }
    void Cancel() { std::lock_guard<std::mutex> guard(mutex); cancelled = true; }
    void Close() {}
    uint32_t GetResults() { return 42; }
    Handler Completed() { std::lock_guard<std::mutex> guard(mutex); return handler; }
    void Completed(Handler const& value) {
        std::lock_guard<std::mutex> guard(mutex);
        handler = value;
    }
    void Finish() {
        Handler callback;
        { std::lock_guard<std::mutex> guard(mutex); state = StatusType::Completed; callback = handler; }
        if (callback) callback(this->get_strong().as<winrt::Windows::Foundation::IAsyncOperation<uint32_t>>(), StatusType::Completed);
    }
};

struct PeripheralWindowsChecks {
    static void Run() {
        auto& mta = WinRT::MtaManager::get();
        // Instantiate the backend in the same translation unit as real scan
        // results, then pass through the frontend builder and type erasure.
        // Direct make_shared here missed the stale adapter ABI regression.
        auto device = AdapterWindows::_make_peripheral(advertising_data_t{});
        Require(!device->weak_from_this().expired(), "production adapter factory lost shared ownership");
        auto factory_weak = device->weak_from_this();
        {
            std::shared_ptr<PeripheralBase> erased = device;
            Peripheral frontend = Factory::build(erased);
            erased.reset();
            device.reset();
            Require(frontend.initialized() && !factory_weak.expired(), "frontend builder lost backend ownership");
            device = factory_weak.lock();
        }
        std::cout << "PASS production Windows adapter factory, weak ownership and frontend builder" << std::endl;
        mta.execute_sync([&]() {
            {
                PeripheralWindows unmanaged(advertising_data_t{});
                auto orphan = std::make_shared<PeripheralWindows::async_connect_attempt_t>();
                orphan->generation = unmanaged.connection_generation_ = 1;
                orphan->deadline = std::chrono::steady_clock::now() + 1s;
                unmanaged.connection_state_ = PeripheralWindows::ConnectionState::Connecting;
                auto completion = orphan->completion.get_future();
                unmanaged._start_device_acquisition(orphan);
                Require(completion.wait_for(0ms) == std::future_status::ready,
                        "missing owner silently waited for connection timeout");
                Require(!completion.get().device_acquired && !orphan->operation,
                        "missing owner started native acquisition");
            }
            device->connection_generation_ = 10;
            device->connection_state_ = PeripheralWindows::ConnectionState::Disconnecting;
            Require(device->_cleanup_connection("offline-no-callback"), "cleanup needed disconnect callback");
            Require(device->connection_state_ == PeripheralWindows::ConnectionState::Disconnected, "Disconnecting persisted");
            const auto generation = device->connection_generation_;
            device->connection_state_ = PeripheralWindows::ConnectionState::Connected;
            device->_handle_disconnect(generation - 1, BluetoothLEDevice{nullptr});
            Require(device->connection_state_ == PeripheralWindows::ConnectionState::Connected, "old callback cleared new generation");
            auto attempt = std::make_shared<PeripheralWindows::async_connect_attempt_t>();
            attempt->generation = generation - 1;
            device->_start_gatt_discovery(attempt, BluetoothCacheMode::Uncached, 1);
            Require(!attempt->completed, "stale attempt ran discovery");
            auto future = attempt->completion.get_future();
            device->_complete_connect_attempt(attempt, {true, false, false, false});
            device->_complete_connect_attempt(attempt, {});
            Require(future.get().timed_out, "late completion replaced timeout result");
            auto pending = winrt::make_self<PendingInfo>();
            device->cancelled_operations_.push_back(pending.as<winrt::Windows::Foundation::IAsyncInfo>());
            Require(!device->_cleanup_connection("offline-pending-io"), "in-flight I/O reused native connection");
            Require(device->connection_state_ == PeripheralWindows::ConnectionState::RecoveryFailed, "missing recovery state");
            pending->state = winrt::Windows::Foundation::AsyncStatus::Completed;
            Require(device->_cleanup_connection("offline-io-complete"), "completed cancellation did not recover");
            Require(device->_cleanup_connection("offline-repeat"), "cleanup not idempotent");
        });
        auto late = winrt::make_self<LateAsync>();
        auto native = late.as<winrt::Windows::Foundation::IAsyncOperation<uint32_t>>();
        auto arrived = std::make_shared<std::promise<void>>();
        auto arrival = arrived->get_future();
        mta.submit_delayed_task([late, arrived]() { late->Finish(); arrived->set_value(); }, 50ms);
        mta.execute_sync([&]() {
            ScopedCancelledOperationSink sink([&](auto op) { device->cancelled_operations_.push_back(op); });
            WinRT::ScopedOperationDeadline budget(std::chrono::steady_clock::now() + 10ms);
            bool timeout = false;
            try { (void)async_get(native); } catch (const WinRT::OperationTimedOut&) { timeout = true; }
            Require(timeout && late->cancelled, "native deadline did not cancel operation");
            Require(!device->_cleanup_connection("offline-async-timeout"), "cancelled native I/O was reused before completion");
        });
        Require(arrival.wait_for(1s) == std::future_status::ready, "late native operation did not complete");
        mta.execute_sync([&]() { Require(device->_cleanup_connection("offline-late-complete"), "late completion did not permit recovery"); });
        std::weak_ptr<PeripheralWindows> weak = device;
        device.reset();
        auto finished = std::make_shared<std::promise<void>>();
        auto future = finished->get_future();
        mta.submit_delayed_task([weak, finished]() {
            Require(!weak.lock(), "delayed task retained destroyed backend");
            finished->set_value();
        }, 10ms);
        Require(future.wait_for(1s) == std::future_status::ready, "late callback did not complete safely");
        std::cout << "PASS Windows cleanup without callback, old generations, pending I/O and lifetime" << std::endl;
    }
};
}  // namespace OrbBle

static void DeadlineChecks() {
    using namespace OrbBle::WinRT;
    auto& mta = MtaManager::get();
    Require(mta.execute_sync<int>([&]() { return mta.execute_sync<int>([]() { return 7; }); }) == 7,
            "nested MTA task deadlocked");
    {
        ScopedOperationDeadline budget(std::chrono::steady_clock::now() + 10ms);
        std::this_thread::sleep_for(15ms);
        bool ran = false, timed_out = false;
        try { mta.execute_sync([&]() { ran = true; }); } catch (const OperationTimedOut&) { timed_out = true; }
        Require(timed_out && !ran, "expired queued task accessed session");
        ScopedCleanupDeadline cleanup;
        mta.execute_sync([&]() { ran = true; });
        Require(ran, "expired budget prevented cleanup");
    }
    auto occupied = std::make_shared<std::promise<void>>();
    auto started = occupied->get_future();
    mta.submit_task([occupied]() { occupied->set_value(); std::this_thread::sleep_for(80ms); });
    started.get();
    bool ran = false, timeout = false;
    const auto before = std::chrono::steady_clock::now();
    {
        ScopedOperationDeadline budget(before + 5ms);
        try { mta.execute_sync([&]() { ran = true; }); } catch (const OperationTimedOut&) { timeout = true; }
    }
    Require(timeout && !ran && std::chrono::steady_clock::now() - before < 60ms, "queue wait exceeded deadline");
    mta.execute_sync([]() {});
    Require(!ran, "cancelled queued task ran after caller returned");
    std::cout << "PASS MTA reentrancy and deadline propagation" << std::endl;
}

static void BatchArgumentValidation() {
    auto snapshot = Snapshot({std::make_shared<ControlledPeripheral>("00:00:00:00:02:00")});
    const size_t indices[] = {0};
    OrbBleBatchProvisionRequest request{};
    request.device_indices = indices;
    request.device_count = std::size(indices);
    request.ssid = "test-wifi";
    request.password = "test-pass";

    // Undersized output buffer must be rejected before provisioning and report zero results.
    std::vector<OrbBleBatchProvisionResult> results(1);
    size_t result_count = results.size();
    request.device_indices = indices;
    request.device_count = 2;
    Require(OrbBle_ProvisionWifiBatch(&snapshot, &request, results.data(), &result_count, nullptr, nullptr) ==
                ORBBLE_STATUS_BUFFER_TOO_SMALL,
            "undersized out_results accepted");
    Require(result_count == 0, "BUFFER_TOO_SMALL did not zero out_result_count");

    // Out-of-range device index must be rejected and report zero results.
    const size_t bad_indices[] = {1};
    request.device_indices = bad_indices;
    request.device_count = std::size(bad_indices);
    result_count = 1;
    Require(OrbBle_ProvisionWifiBatch(&snapshot, &request, results.data(), &result_count, nullptr, nullptr) ==
                ORBBLE_STATUS_INVALID_ARGUMENT,
            "out-of-range device index accepted");
    Require(result_count == 0, "INVALID_ARGUMENT did not zero out_result_count");

    std::cout << "PASS batch argument validation zeroes out_result_count on early exit" << std::endl;
}

int main() {
    try {
        DeadlineChecks();
        OrbBle::PeripheralWindowsChecks::Run();
        VendorPlatformRoutingChecks::Run();
        PartialRefreshAndLeases();
        PollingOutcomes();
        PollingQueryCutoff();
        BatchPhaseBarrier();
        IndependentDevicePolling();
        RoundRobinPolling();
        BatchQueuedConcurrency();
        BatchArgumentValidation();
        std::cout << "All Windows provisioning checks passed (offline; no radio operations)." << std::endl;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << std::endl;
        return 1;
    }
}
