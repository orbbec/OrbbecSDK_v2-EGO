#pragma once

#include "platform/BleError.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>

namespace orb::ble {

class CancellationToken {
public:
    bool IsCancelled() const noexcept { return state_ && state_->load(std::memory_order_acquire); }
private:
    friend class CancellationSource;
    explicit CancellationToken(std::shared_ptr<std::atomic<bool>> state) : state_(std::move(state)) {}
    std::shared_ptr<std::atomic<bool>> state_;
public:
    CancellationToken() = default;
};

class CancellationSource {
public:
    CancellationSource() : state_(std::make_shared<std::atomic<bool>>(false)) {}
    CancellationToken Token() const { return CancellationToken(state_); }
    void Cancel() noexcept { state_->store(true, std::memory_order_release); }
private:
    std::shared_ptr<std::atomic<bool>> state_;
};

struct OperationContext {
    using Clock = std::chrono::steady_clock;
    Clock::time_point deadline = Clock::time_point::max();
    CancellationToken cancellation;

    static OperationContext WithTimeout(std::chrono::milliseconds timeout, CancellationToken token = {}) {
        if (timeout.count() < 0) throw BleError(ErrorCode::InvalidArgument, "Negative operation timeout.");
        return {Clock::now() + timeout, std::move(token)};
    }
    bool IsExpired() const { return Clock::now() >= deadline; }
    // Time left on the same absolute deadline. Queueing, discovery and retries
    // share it, so a request that waited in a platform queue reports a shorter
    // remainder instead of restarting its own timeout.
    std::chrono::milliseconds Remaining() const {
        if (deadline == Clock::time_point::max()) return std::chrono::milliseconds::max();
        const Clock::time_point now = Clock::now();
        if (now >= deadline) return std::chrono::milliseconds::zero();
        return std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
    }
    // Upper bound for a platform wait. Never unbounded, even without a budget, so
    // a call without a deadline still cannot hang a cleanup or a queue slot.
    std::chrono::milliseconds BoundedWait(std::chrono::milliseconds fallback) const {
        if (deadline == Clock::time_point::max()) return fallback;
        return std::min(Remaining(), fallback);
    }
    void Check() const {
        if (cancellation.IsCancelled()) throw BleError(ErrorCode::Cancelled, "BLE operation cancelled.");
        if (Clock::now() >= deadline) throw BleError(ErrorCode::Timeout, "BLE operation deadline expired.");
    }
};

}  // namespace orb::ble
