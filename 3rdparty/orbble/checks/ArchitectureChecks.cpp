#include "session/BleSession.h"
#include "platform/CallbackGate.h"
#include "platform/BackendFactory.h"
#include "BleProtocolCodec.h"
#include <atomic>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace orb::ble;
using namespace std::chrono_literals;

static void Require(bool value, const char* description) {
    if (!value) throw std::runtime_error(description);
}
template<class Function> static void Expect(ErrorCode code, Function function) {
    try { function(); } catch (const BleError& error) { Require(error.code() == code, "Unexpected BLE error code"); return; }
    throw std::runtime_error("Expected BLE error was not raised");
}

class TestPeripheral final : public IBlePeripheral {
public:
    explicit TestPeripheral(std::string address, std::string name = "same-name") {
        info = {address, std::move(name), address, AddressType::Public, -55, true};
    }
    DeviceInfo info;
    bool connected = false, fail_connect = false, fail_disconnect = false;
    unsigned connects = 0, disconnects = 0;
    Bytes value{1, 2, 3};
    DeviceInfo Info() const override { return info; }
    void Connect(const OperationContext& context) override {
        context.Check(); ++connects; connected = true;
        if (fail_connect) throw BleError(ErrorCode::OperationFailed, "partial native connect failure");
    }
    void Disconnect() override {
        ++disconnects;
        if (fail_disconnect) throw BleError(ErrorCode::OperationFailed, "native cleanup failure");
        connected = false;
    }
    bool IsConnected() const override { return connected; }
    std::vector<ServiceInfo> Services(const OperationContext& context) override { context.Check(); return {{"service", {}}}; }
    std::uint16_t GetMtu(const OperationContext& context) override { context.Check(); return 247; }
    Bytes Read(const CharacteristicId&, const OperationContext& context) override { context.Check(); return value; }
    void WriteRequest(const CharacteristicId&, const Bytes& bytes, const OperationContext& context) override { context.Check(); value = bytes; }
    void WriteCommand(const CharacteristicId& id, const Bytes& bytes, const OperationContext& context) override { WriteRequest(id, bytes, context); }
    void Subscribe(const CharacteristicId&, SubscriptionMode, ValueCallback, const OperationContext&) override {}
    void Unsubscribe(const CharacteristicId&) override {}
};

static void CheckSnapshotAndLeases() {
    auto first = std::make_shared<TestPeripheral>("AA:BB:CC:DD:EE:01");
    auto updated = std::make_shared<TestPeripheral>("aa:bb:cc:dd:ee:01", "renamed");
    auto second = std::make_shared<TestPeripheral>("AA:BB:CC:DD:EE:02");
    ScanSnapshot snapshot({first, second, updated});
    Require(snapshot.Entries().size() == 2, "Snapshot must deduplicate addresses");
    Require(snapshot.At(0).device.name == "renamed" && snapshot.At(1).peripheral == second, "Updates must preserve stable indices");
    Expect(ErrorCode::InvalidArgument, [&] { snapshot.At(2); });
    BleSession session;
    session.Connect(snapshot, 0);
    ScanSnapshot another({first});
    BleSession contender;
    Expect(ErrorCode::Busy, [&] { contender.Connect(another, 0); });
    Require(first->connects == 0, "Cross-snapshot lease must block before native connection");
    session.Disconnect();
    contender.Connect(another, 0);
    contender.Disconnect();
    // Same display name is not a device identity.
    session.Connect(snapshot, 0);
    contender.Connect(snapshot, 1);
    Require(session.GetMtu() == 247 && contender.IsConnected(), "Independent devices must connect concurrently");
    session.WriteRequest({"service", "characteristic"}, {9, 8});
    Require(session.Read({"service", "characteristic"}) == Bytes({9, 8}), "Session read/write route failed");
    session.Disconnect(); contender.Disconnect();
    std::weak_ptr<IBlePeripheral> retained;
    {
        auto device = std::make_shared<TestPeripheral>("AA:BB:CC:DD:EE:03");
        retained = device;
        ScanSnapshot transient({device});
        session.Connect(transient, 0);
    }
    Require(!retained.expired() && session.IsConnected(), "Session must retain the native object after snapshot destruction");
    session.Disconnect();
    Require(retained.expired(), "Disconnect must release the owned object");
}

static void CheckFailureCleanup() {
    auto peripheral = std::make_shared<TestPeripheral>("AA:BB:CC:DD:EE:04");
    ScanSnapshot snapshot({peripheral});
    BleSession session, contender;
    peripheral->fail_connect = true;
    Expect(ErrorCode::OperationFailed, [&] { session.Connect(snapshot, 0); });
    Require(!peripheral->connected && peripheral->disconnects == 1, "Partial connect must be cleaned up");
    peripheral->fail_connect = false;
    contender.Connect(snapshot, 0); contender.Disconnect();
    session.Connect(snapshot, 0);
    peripheral->fail_disconnect = true;
    Expect(ErrorCode::OperationFailed, [&] { session.Disconnect(); });
    Expect(ErrorCode::Busy, [&] { contender.Connect(snapshot, 0); });
    peripheral->fail_disconnect = false;
    session.Disconnect();
    contender.Connect(snapshot, 0); contender.Disconnect();
    Expect(ErrorCode::NotConnected, [&] { session.Read({"s", "c"}); });
}

static void CheckDeadlinesAndCancellation() {
    CancellationSource source;
    auto context = OperationContext::WithTimeout(1s, source.Token());
    source.Cancel();
    Expect(ErrorCode::Cancelled, [&] { context.Check(); });
    auto peripheral = std::make_shared<TestPeripheral>("AA:BB:CC:DD:EE:05");
    ScanSnapshot snapshot({peripheral}); BleSession session;
    Expect(ErrorCode::Cancelled, [&] { session.Connect(snapshot, 0, context); });
    Require(peripheral->connects == 0, "Cancelled call must not touch the native backend");
    Expect(ErrorCode::Timeout, [&] { OperationContext::WithTimeout(0ms).Check(); });
    Expect(ErrorCode::InvalidArgument, [&] { OperationContext::WithTimeout(-1ms); });
}

static void CheckCallbackLifetime() {
    CallbackGate gate;
    std::promise<void> entered, released;
    auto release = released.get_future().share();
    auto callback = std::async(std::launch::async, [&] {
        gate.Dispatch([&] { entered.set_value(); release.wait(); });
    });
    entered.get_future().wait();
    auto close = std::async(std::launch::async, [&] { gate.Close(); });
    Require(close.wait_for(20ms) == std::future_status::timeout, "Closing must drain active callbacks");
    released.set_value(); callback.get(); close.get();
    bool invoked = false;
    gate.Dispatch([&] { invoked = true; });
    Require(!invoked, "Revoked callbacks must never execute");
    CallbackGate exception_gate;
    exception_gate.Dispatch([] { throw std::runtime_error("client error"); });
    exception_gate.Close();
}

static void CheckProtocol() {
    const auto* digits = reinterpret_cast<const std::uint8_t*>("123456789");
    Require(OrbBle::Protocol::ComputeCrc16(digits, 9) == 0x4b37, "CRC-16 baseline vector failed");
    const Bytes expected{0x47,0x4d,0x0c,0x00,0x01,0x00,0x02,0x00,0x81,0xe1,0x01,0x02};
    const std::uint8_t payload[]{1, 2};
    Require(OrbBle::Protocol::BuildRequestFrame(1, 2, payload, 2) == expected, "Protocol wire format changed");
    Bytes response{0x52,0x42,0x0e,0x00,0x01,0x00,0x02,0x00,0x00,0x00,0x81,0xe1,0x01,0x02};
    OrbBle::Protocol::DecodedResponse decoded;
    std::string error;
    Require(OrbBle::Protocol::DecodeResponseFrame(response.data(), response.size(), &decoded, &error), "Valid response rejected");
    Require(decoded.request_id == 2 && decoded.payload == Bytes({1, 2}), "Response content changed");
    response.back() ^= 0xff;
    Require(!OrbBle::Protocol::DecodeResponseFrame(response.data(), response.size(), &decoded, &error), "Corrupt CRC accepted");
}

int main() {
    try {
        CheckSnapshotAndLeases(); CheckFailureCleanup(); CheckDeadlinesAndCancellation();
        CheckCallbackLifetime(); CheckProtocol();
#if defined(ORBBLE_EXPECT_VENDOR)
        Require(CreateBackend()->Name() == "orbble", "Backend factory did not select transition implementation");
#else
        Expect(ErrorCode::NotSupported, [] { CreateBackend(); });
#endif
        std::cout << "Architecture checks passed: snapshot, leases, cleanup, deadlines, callbacks, protocol.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 1;
    }
}
