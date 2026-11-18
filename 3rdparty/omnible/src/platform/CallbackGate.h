#pragma once

#include <condition_variable>
#include <functional>
#include <mutex>

namespace omnible { namespace ble {

// Backend callbacks may run concurrently. Close() is called off the callback thread.
// Exceptions from client callbacks must never unwind through the OS BLE stack.
class CallbackGate {
public:
    template<class Callback> void Dispatch(Callback callback) noexcept {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (closed_) return;
            ++active_;
        }
        try { callback(); } catch (...) {}
        {
            std::lock_guard<std::mutex> lock(mutex_);
            --active_;
        }
        drained_.notify_all();
    }
    void Close() {
        std::unique_lock<std::mutex> lock(mutex_);
        closed_ = true;
        drained_.wait(lock, [this] { return active_ == 0; });
    }
private:
    std::mutex mutex_;
    std::condition_variable drained_;
    std::size_t active_ = 0;
    bool closed_ = false;
};

} }  // namespace omnible::ble
