#include "session/BleSession.h"
#include "session/SharedMutex.h"
#include "platform/CallbackGate.h"
#include "platform/BackendFactory.h"
#include "BleProtocolCodec.h"
#include <atomic>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace orb::ble;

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
        // DeviceInfo carries default member initializers, so it is not an
        // aggregate under C++11 and cannot be brace-initialized.
        info.id = address;
        info.name = std::move(name);
        info.address = address;
        info.address_type = AddressType::Public;
        info.rssi = -55;
        info.connectable = true;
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
    auto context = OperationContext::WithTimeout(std::chrono::seconds(1), source.Token());
    source.Cancel();
    Expect(ErrorCode::Cancelled, [&] { context.Check(); });
    auto peripheral = std::make_shared<TestPeripheral>("AA:BB:CC:DD:EE:05");
    ScanSnapshot snapshot({peripheral}); BleSession session;
    Expect(ErrorCode::Cancelled, [&] { session.Connect(snapshot, 0, context); });
    Require(peripheral->connects == 0, "Cancelled call must not touch the native backend");
    Expect(ErrorCode::Timeout, [&] { OperationContext::WithTimeout(std::chrono::milliseconds(0)).Check(); });
    Expect(ErrorCode::InvalidArgument, [&] { OperationContext::WithTimeout(std::chrono::milliseconds(-1)); });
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
    Require(close.wait_for(std::chrono::milliseconds(20)) == std::future_status::timeout, "Closing must drain active callbacks");
    released.set_value(); callback.get(); close.get();
    bool invoked = false;
    gate.Dispatch([&] { invoked = true; });
    Require(!invoked, "Revoked callbacks must never execute");
    CallbackGate exception_gate;
    exception_gate.Dispatch([] { throw std::runtime_error("client error"); });
    exception_gate.Close();
}

static void CheckSharedMutex() {
    using orb::ble::ReaderLock;
    using orb::ble::SharedMutex;
    const auto unbounded = std::chrono::steady_clock::time_point::max();

    SharedMutex mutex;
    std::atomic<int> readers_active(0);
    std::atomic<int> max_readers(0);
    std::promise<void> first_inside, second_inside, release_readers;
    std::shared_future<void> release = release_readers.get_future().share();

    auto hold = [&](std::promise<void>& entered) {
        ReaderLock lock(mutex, unbounded);
        Require(lock.locked(), "An unbounded reader lock must always be acquired");
        const int now = ++readers_active;
        int previous = max_readers.load();
        while (previous < now && !max_readers.compare_exchange_weak(previous, now)) {}
        entered.set_value();
        release.wait();
        --readers_active;
    };

    auto first = std::async(std::launch::async, [&] { hold(first_inside); });
    first_inside.get_future().wait();
    auto second = std::async(std::launch::async, [&] { hold(second_inside); });
    second_inside.get_future().wait();
    Require(max_readers.load() == 2, "Two readers must hold the shared lock at the same time");

    std::atomic<bool> writer_acquired(false);
    auto writer = std::async(std::launch::async, [&] {
        std::unique_lock<SharedMutex> lock(mutex);
        writer_acquired.store(true);
    });
    Require(writer.wait_for(std::chrono::milliseconds(50)) == std::future_status::timeout,
            "A writer must wait while a reader holds the lock");

    // Writer preference: a reader arriving after a queued writer must not jump
    // ahead of it, otherwise a long scan can starve behind steady readers.
    ReaderLock late(mutex, std::chrono::steady_clock::now() + std::chrono::milliseconds(50));
    Require(!late.locked(), "A queued writer must block a new reader");

    release_readers.set_value();
    first.get();
    second.get();
    writer.get();
    Require(writer_acquired.load(), "The writer must be acquired once readers drain");

    ReaderLock after(mutex, std::chrono::steady_clock::now() + std::chrono::milliseconds(50));
    Require(after.locked(), "A reader must be acquired once the writer releases");

    SharedMutex bounded;
    std::unique_lock<SharedMutex> held(bounded);
    ReaderLock blocked(bounded, std::chrono::steady_clock::now() + std::chrono::milliseconds(20));
    Require(!blocked.locked(), "A bounded reader must report failure instead of blocking forever");
    held.unlock();
    ReaderLock acquired(bounded, std::chrono::steady_clock::now() + std::chrono::milliseconds(50));
    Require(acquired.locked(), "A reader must be acquired once the writer releases");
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
        CheckCallbackLifetime(); CheckSharedMutex(); CheckProtocol();
#if defined(ORBBLE_EXPECT_NATIVE)
        // The native backend is per platform; each build selects its own.
#if defined(_WIN32)
        Require(CreateBackend()->Name() == "windows", "Backend factory did not select the native Windows backend");
#elif defined(__APPLE__)
        Require(CreateBackend()->Name() == "apple", "Backend factory did not select the native CoreBluetooth backend");
#elif defined(__ANDROID__)
        Require(CreateBackend()->Name() == "android", "Backend factory did not select the native Android backend");
#else
        Require(CreateBackend()->Name() == "linux", "Backend factory did not select the native Linux backend");
#endif
#else
        Expect(ErrorCode::NotSupported, [] { CreateBackend(); });
#endif
        std::cout << "Architecture checks passed: snapshot, leases, cleanup, deadlines, callbacks, protocol.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 1;
    }
}
