#pragma once

#include "OperationDeadline.h"
#include <cstdint>
#include <functional>
#include <exception>
#include <string>

#include <orbble/Exceptions.h>
#include <orbble/Types.h>

#include "winrt/Windows.Foundation.h"
#include "winrt/Windows.Storage.Streams.h"
#include "winrt/base.h"

using namespace winrt::Windows;
using namespace winrt::Windows::Storage::Streams;

constexpr uint32_t TEN_SECONDS_IN_MSECS = 10000;

namespace OrbBle {
void initialize_winrt();

std::string _mac_address_to_str(uint64_t mac_address);
uint64_t _str_to_mac_address(std::string mac_address);
BluetoothAddress _bluetooth_address_from_id(const std::string& device_id);

winrt::guid uuid_to_guid(const std::string& uuid);
std::string guid_to_uuid(const winrt::guid& guid);

ByteArray ibuffer_to_bytearray(const IBuffer& buffer);
IBuffer bytearray_to_ibuffer(const ByteArray& array);

std::string hresult_to_string(winrt::hresult hr);

// Only the serialized backend task installs this sink. Retain cancelled operations
// until they have completed before allowing reuse of the native connection.
inline thread_local std::function<void(Foundation::IAsyncInfo)> cancelled_operation_sink;

class ScopedCancelledOperationSink {
public:
    explicit ScopedCancelledOperationSink(std::function<void(Foundation::IAsyncInfo)> sink)
        : previous_(std::move(cancelled_operation_sink)) { cancelled_operation_sink = std::move(sink); }
    ~ScopedCancelledOperationSink() { cancelled_operation_sink = std::move(previous_); }
private:
    std::function<void(Foundation::IAsyncInfo)> previous_;
};

template <typename async_t>
static auto async_get(async_t const& async) {
    try {
        if (async.Status() == Foundation::AsyncStatus::Started) {
            wait_for_completed(async, WinRT::RemainingOperationMilliseconds(TEN_SECONDS_IN_MSECS));
        }
        if (async.Status() == Foundation::AsyncStatus::Started) throw WinRT::OperationTimedOut();
        WinRT::CheckOperationDeadline();
    } catch (const WinRT::OperationTimedOut&) {
        try { async.Cancel(); } catch (...) {}
        if (cancelled_operation_sink) cancelled_operation_sink(async.template as<Foundation::IAsyncInfo>());
        throw;
    }
    try {
        return async.GetResults();
    } catch (const winrt::hresult_error& err) {
        throw OrbBle::Exception::WinRTException(err.code().value, winrt::to_string(err.message()));
    } catch (const std::exception& err) {
        throw OrbBle::Exception::BaseException(err.what());
    }
}

}  // namespace OrbBle
