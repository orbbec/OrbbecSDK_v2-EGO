#pragma once

// Reader/writer lock for the scan/connect exclusion on Windows. CMake selects
// one implementation through the OMNIBLE_CXX_STANDARD option; C++17 uses the
// standard shared-mutex primitive, while C++11 keeps a hand-rolled lock.

#include <chrono>

#if defined(OMNIBLE_CXX17)
#include "session/compat/cpp17/SharedMutex.h"
#else
#include "session/compat/cpp11/SharedMutex.h"
#endif

namespace omnible { namespace ble {

// Reader-side guard. An unbounded deadline blocks until the lock is available;
// otherwise only `locked()` tells whether the shared lock is owned.
class ReaderLock {
public:
    ReaderLock(SharedMutex& mutex, std::chrono::steady_clock::time_point deadline)
        : mutex_(&mutex), locked_(false) {
        if (deadline == std::chrono::steady_clock::time_point::max()) {
            mutex_->lock_shared();
            locked_ = true;
        } else {
            locked_ = mutex_->try_lock_shared_until(deadline);
        }
    }

    ~ReaderLock() {
        if (locked_) mutex_->unlock_shared();
    }

    ReaderLock(const ReaderLock&) = delete;
    ReaderLock& operator=(const ReaderLock&) = delete;

    bool locked() const { return locked_; }

private:
    SharedMutex* mutex_;
    bool locked_;
};

} }  // namespace omnible::ble
