#pragma once

// Language level: C++11. This is self-developed code, not a vendor adapter, so it
// must not use nested namespace definitions, generic lambdas, or C++14/17 library
// types. WRL (wrl/client.h, wrl/wrappers/corewrappers.h) and the raw ABI headers
// replace C++/WinRT, whose base header requires C++17.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "platform/BleError.h"
#include "platform/BleTypes.h"
#include "platform/OperationContext.h"

#include <windows.h>
#include <asyncinfo.h>
#include <roapi.h>
#include <windows.storage.streams.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <wrl/wrappers/corewrappers.h>

#include <chrono>
#include <cstdint>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

namespace omnible { namespace ble { namespace windows {

using Clock = std::chrono::steady_clock;

// One absolute deadline shared by queueing, discovery, reads and writes. It is
// thread local so every nested call on the MTA thread sees the same budget
// instead of restarting its own timeout.
Clock::time_point& CurrentDeadline();
void CheckDeadline();
bool DeadlineExpired();
Clock::time_point EffectiveDeadline(std::chrono::milliseconds fallback);

class DeadlineScope {
public:
    explicit DeadlineScope(Clock::time_point deadline);
    ~DeadlineScope();
    DeadlineScope(const DeadlineScope&) = delete;
    DeadlineScope& operator=(const DeadlineScope&) = delete;
private:
    Clock::time_point previous_;
};

// Native cleanup must run even after the caller's logical budget expired.
class CleanupDeadlineScope {
public:
    CleanupDeadlineScope();
    ~CleanupDeadlineScope();
    CleanupDeadlineScope(const CleanupDeadlineScope&) = delete;
    CleanupDeadlineScope& operator=(const CleanupDeadlineScope&) = delete;
private:
    Clock::time_point previous_;
};

// Maps WinRT/HRESULT failures onto the portable error vocabulary. Device-level
// failures must stay distinguishable from a plain operation failure so the C API
// can report DEVICE_NOT_FOUND/TIMEOUT exactly as the baseline does.
void ThrowIfFailed(HRESULT result, const char* operation);
std::string HResultText(HRESULT result);

std::string ToUtf8(HSTRING value);
Microsoft::WRL::Wrappers::HString ToHString(const std::string& value);

GUID UuidToGuid(const std::string& uuid);
std::string GuidToUuid(const GUID& guid);

std::string AddressToString(std::uint64_t address);
bool TryParseAddress(const std::string& text, std::uint64_t* address);

Bytes BufferToBytes(ABI::Windows::Storage::Streams::IBuffer* buffer);
Microsoft::WRL::ComPtr<ABI::Windows::Storage::Streams::IBuffer> BytesToBuffer(const Bytes& data);

// Activates a runtime class through RoActivateInstance. The returned pointer is
// the requested ABI interface, never a projection.
template <typename Interface>
Microsoft::WRL::ComPtr<Interface> ActivateInstance(const wchar_t* className) {
    Microsoft::WRL::ComPtr<IInspectable> inspectable;
    Microsoft::WRL::Wrappers::HStringReference reference(className);
    HRESULT result = ::RoActivateInstance(reference.Get(), inspectable.GetAddressOf());
    ThrowIfFailed(result, "activate Windows runtime class");
    Microsoft::WRL::ComPtr<Interface> instance;
    result = inspectable.As(&instance);
    ThrowIfFailed(result, "query Windows runtime class interface");
    return instance;
}

// Resolves a static runtime class through RoGetActivationFactory.
template <typename Statics>
Microsoft::WRL::ComPtr<Statics> ActivationFactory(const wchar_t* className) {
    Microsoft::WRL::ComPtr<Statics> factory;
    Microsoft::WRL::Wrappers::HStringReference reference(className);
    HRESULT result = ::RoGetActivationFactory(reference.Get(), IID_PPV_ARGS(&factory));
    ThrowIfFailed(result, "get Windows runtime activation factory");
    return factory;
}

// Waits for one WinRT async operation on the current thread. The budget is the
// smaller of the caller's absolute deadline and now + fallback. On expiry the
// native operation is cancelled before the timeout is reported.
template <typename Operation>
void WaitForAsync(Operation* operation, std::chrono::milliseconds fallback) {
    if (!operation) throw BleError(ErrorCode::OperationFailed, "Windows async operation is null.");
    Microsoft::WRL::ComPtr<ABI::Windows::Foundation::IAsyncInfo> info;
    HRESULT result = operation->QueryInterface(IID_PPV_ARGS(&info));
    ThrowIfFailed(result, "query async operation state");

    const Clock::time_point deadline = EffectiveDeadline(fallback);
    for (;;) {
        ABI::Windows::Foundation::AsyncStatus status = ABI::Windows::Foundation::AsyncStatus::Started;
        result = info->get_Status(&status);
        ThrowIfFailed(result, "read async operation status");
        if (status != ABI::Windows::Foundation::AsyncStatus::Started) {
            if (status == ABI::Windows::Foundation::AsyncStatus::Canceled)
                throw BleError(ErrorCode::Cancelled, "Windows BLE operation was cancelled.");
            if (status == ABI::Windows::Foundation::AsyncStatus::Error) {
                HRESULT error = E_FAIL;
                info->get_ErrorCode(&error);
                ThrowIfFailed(error, "await Windows BLE operation");
                throw BleError(ErrorCode::OperationFailed, "Windows BLE operation failed.");
            }
            return;
        }
        if (Clock::now() >= deadline) {
            info->Cancel();
            // Give the platform a bounded moment to acknowledge the cancel. A
            // cancelled GATT call that is still in flight would otherwise overlap
            // the next operation on the same characteristic.
            const Clock::time_point cancel_limit = Clock::now() + std::chrono::seconds(2);
            while (Clock::now() < cancel_limit) {
                ABI::Windows::Foundation::AsyncStatus cancelled = ABI::Windows::Foundation::AsyncStatus::Started;
                if (FAILED(info->get_Status(&cancelled)) ||
                    cancelled != ABI::Windows::Foundation::AsyncStatus::Started)
                    break;
                ::Sleep(2);
            }
            throw BleError(ErrorCode::Timeout, "Windows BLE operation exceeded its deadline.");
        }
        ::Sleep(2);
    }
}


// Completed handler for one WinRT IAsyncOperation. WRL instead of C++/WinRT so
// the Windows backend keeps its C++11 language level. The handler only signals a
// condition variable; the operation's Results are read on the waiter's thread.
template <typename AsyncOperationInterface>
class AsyncOperationCompletedHandler final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          ABI::Windows::Foundation::IAsyncOperationCompletedHandler<AsyncOperationInterface*> > {
public:
    explicit AsyncOperationCompletedHandler(std::shared_ptr<std::atomic<int> > state) : state_(std::move(state)) {}

    HRESULT STDMETHODCALLTYPE Invoke(ABI::Windows::Foundation::IAsyncOperation<AsyncOperationInterface*>*,
                                     ABI::Windows::Foundation::AsyncStatus status) override {
        // Record the status before releasing the waiter so it observes the final
        // value. Only the first completion wins; a late callback after a timeout
        // must not touch a scope that has already returned.
        int expected = 0;
        if (state_->compare_exchange_strong(expected, 1)) {
            status_.store(static_cast<int>(status));
            state_->store(2);
            std::mutex* mutex = mutex_.load();
            std::condition_variable* ready = ready_.load();
            if (mutex && ready) {
                std::lock_guard<std::mutex> lock(*mutex);
                ready->notify_all();
            }
        }
        return S_OK;
    }

    void Bind(std::mutex* mutex, std::condition_variable* ready) {
        mutex_.store(mutex);
        ready_.store(ready);
    }

    ABI::Windows::Foundation::AsyncStatus Status() const {
        return static_cast<ABI::Windows::Foundation::AsyncStatus>(status_.load());
    }

private:
    std::shared_ptr<std::atomic<int> > state_;
    std::atomic<int> status_{static_cast<int>(ABI::Windows::Foundation::AsyncStatus::Started)};
    // Read by the WinRT callback thread and cleared by the waiter after a
    // timeout, so both ends must use atomic access.
    std::atomic<std::mutex*> mutex_{nullptr};
    std::atomic<std::condition_variable*> ready_{nullptr};
};

namespace detail {

// Starts `operation` on `handler`, then waits on the calling thread for its
// completion. The WinRT async call itself runs on the platform's worker, so the
// caller's thread - not the shared MTA thread - absorbs the wait. That is what
// lets several devices connect at the same time. Returns true when the operation
// completed and false when it was canceled or failed; the caller reads Results.
template <typename AsyncOperationInterface>
bool AwaitAsyncOperation(ABI::Windows::Foundation::IAsyncOperation<AsyncOperationInterface*>* operation,
                         std::chrono::milliseconds fallback) {
    std::mutex mutex;
    std::condition_variable ready;
    std::shared_ptr<std::atomic<int> > state = std::make_shared<std::atomic<int> >(0);
    Microsoft::WRL::ComPtr<AsyncOperationCompletedHandler<AsyncOperationInterface> > handler =
        Microsoft::WRL::Make<AsyncOperationCompletedHandler<AsyncOperationInterface> >(state);
    handler->Bind(&mutex, &ready);
    const HRESULT result = operation->put_Completed(handler.Get());
    ThrowIfFailed(result, "register async completion handler");

    const Clock::time_point deadline = EffectiveDeadline(fallback);
    bool done = false;
    {
        std::unique_lock<std::mutex> lock(mutex);
        done = ready.wait_until(lock, deadline, [&state] {
            return state->load() == 2;
        });
    }
    if (!done || state->load() != 2) {
        // The operation may still be in flight. Cancel it and detach the handler
        // so a late callback cannot touch this stack frame after we return.
        ABI::Windows::Foundation::IAsyncInfo* info = nullptr;
        if (SUCCEEDED(operation->QueryInterface(IID_PPV_ARGS(&info))) && info) {
            info->Cancel();
            info->Release();
        }
        handler->Bind(nullptr, nullptr);
        return false;
    }
    return handler->Status() == ABI::Windows::Foundation::AsyncStatus::Completed;
}

}  // namespace detail
} } }  // namespace omnible::ble::windows
