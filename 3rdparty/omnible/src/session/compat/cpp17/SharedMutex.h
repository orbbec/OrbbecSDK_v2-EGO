#pragma once

// Language level: C++17. Uses std::shared_mutex but retains the custom
// writer-preference queue so a long scan cannot starve behind steady readers.

#include <chrono>
#include <shared_mutex>
// std::condition_variable accepts only std::unique_lock<std::mutex>; the
// shared-mutex implementation requires a lock on std::shared_mutex.
#include <condition_variable>

namespace omnible { namespace ble {

class SharedMutex {
public:
    SharedMutex() = default;
    SharedMutex(const SharedMutex&) = delete;
    SharedMutex& operator=(const SharedMutex&) = delete;

    void lock() {
        std::unique_lock<std::shared_mutex> guard(mutex_);
        while (writer_) ready_.wait(guard);
        writer_ = true;
        while (readers_ != 0) ready_.wait(guard);
    }

    void unlock() {
        {
            std::lock_guard<std::shared_mutex> guard(mutex_);
            writer_ = false;
        }
        ready_.notify_all();
    }

    bool try_lock() {
        std::lock_guard<std::shared_mutex> guard(mutex_);
        if (writer_ || readers_ != 0) return false;
        writer_ = true;
        return true;
    }

    bool try_lock_until(std::chrono::steady_clock::time_point deadline) {
        std::unique_lock<std::shared_mutex> guard(mutex_);
        while (writer_ || readers_ != 0) {
            if (deadline == std::chrono::steady_clock::time_point::max()) {
                ready_.wait(guard);
            } else if (ready_.wait_until(guard, deadline) == std::cv_status::timeout) {
                return false;
            }
        }
        writer_ = true;
        return true;
    }

    void lock_shared() {
        std::unique_lock<std::shared_mutex> guard(mutex_);
        while (writer_) ready_.wait(guard);
        ++readers_;
    }

    void unlock_shared() {
        bool last = false;
        {
            std::lock_guard<std::shared_mutex> guard(mutex_);
            last = --readers_ == 0;
        }
        if (last) ready_.notify_all();
    }

    bool try_lock_shared_until(std::chrono::steady_clock::time_point deadline) {
        std::unique_lock<std::shared_mutex> guard(mutex_);
        while (writer_) {
            if (deadline == std::chrono::steady_clock::time_point::max()) {
                ready_.wait(guard);
            } else if (ready_.wait_until(guard, deadline) == std::cv_status::timeout) {
                return false;
            }
        }
        ++readers_;
        return true;
    }

private:
    std::shared_mutex mutex_;
    std::condition_variable_any ready_;
    bool writer_ = false;
    int readers_ = 0;
};

} }  // namespace omnible::ble
