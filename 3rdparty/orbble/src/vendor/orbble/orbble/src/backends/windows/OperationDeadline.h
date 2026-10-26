#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <stdexcept>

namespace OrbBle::WinRT {

using OperationTime = std::chrono::steady_clock::time_point;
inline thread_local OperationTime operation_deadline = OperationTime::max();

class OperationTimedOut : public std::runtime_error {
public:
    OperationTimedOut() : std::runtime_error("Windows BLE operation deadline exceeded.") {}
};

// Carries one absolute budget through queueing, discovery, writes and reads.
// Nested scopes can shorten a budget but cannot restart it.
class ScopedOperationDeadline {
public:
    explicit ScopedOperationDeadline(OperationTime deadline) : previous_(operation_deadline) {
        operation_deadline = std::min(previous_, deadline);
    }
    ~ScopedOperationDeadline() { operation_deadline = previous_; }
    ScopedOperationDeadline(const ScopedOperationDeadline&) = delete;
    ScopedOperationDeadline& operator=(const ScopedOperationDeadline&) = delete;
private:
    OperationTime previous_;
};

// Resource release must run even after the caller's logical budget expires.
class ScopedCleanupDeadline {
public:
    ScopedCleanupDeadline() : previous_(operation_deadline) { operation_deadline = OperationTime::max(); }
    ~ScopedCleanupDeadline() { operation_deadline = previous_; }
private:
    OperationTime previous_;
};

inline void CheckOperationDeadline() {
    if (std::chrono::steady_clock::now() >= operation_deadline) throw OperationTimedOut();
}

inline uint32_t RemainingOperationMilliseconds(uint32_t fallback = 10000) {
    CheckOperationDeadline();
    if (operation_deadline == OperationTime::max()) return fallback;
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
        operation_deadline - std::chrono::steady_clock::now()).count();
    return static_cast<uint32_t>(std::max<int64_t>(1, std::min<int64_t>(fallback, remaining)));
}

}  // namespace OrbBle::WinRT
