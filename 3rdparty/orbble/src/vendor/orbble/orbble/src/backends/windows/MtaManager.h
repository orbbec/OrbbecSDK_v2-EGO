#pragma once

#include <winrt/base.h>
#include "OperationDeadline.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <type_traits>
#include <orbble/Config.h>

namespace OrbBle {
    namespace WinRT {
class MtaManager {
public:
    static MtaManager& get() { return *get_shared(); }

    // Delayed tasks hold this shared_ptr, so a timer that fires while the
    // process is tearing the manager down stays valid until it submits.
    static std::shared_ptr<MtaManager> get_shared() {
        static std::shared_ptr<MtaManager> instance(new MtaManager());
        return instance;
    }

    void submit_task(std::function<void()> task);
    // Runs the task on the MTA thread after the given delay. Sleeping on the
    // MTA thread itself would stall every pending WinRT operation, so the wait
    // happens on a detached timer thread instead.
    void submit_delayed_task(std::function<void()> task, std::chrono::milliseconds delay);
    void stop();

    // Public so the shared_ptr deleter used by get_shared() can destroy the
    // singleton; construction stays private, so get_shared() is the only way in.
    ~MtaManager();

    template<typename T>
    T execute_sync(std::function<T()> task) {
        // Connection/cache ownership is serialized even when the legacy
        // experimental apartment flag is disabled. Nested calls run inline.
        if (on_mta_thread_) {
            CheckOperationDeadline();
            return task();
        }
        auto promise = std::make_shared<std::promise<T>>();
        auto future = promise->get_future();
        auto state = std::make_shared<std::atomic<int>>(0); // queued, running, cancelled
        const auto deadline = operation_deadline;
        submit_task([promise, state, task = std::move(task), deadline]() {
            int queued = 0;
            if (!state->compare_exchange_strong(queued, 1)) return;
            try {
                ScopedOperationDeadline budget(deadline);
                CheckOperationDeadline();
                if constexpr (std::is_void_v<T>) {
                    task();
                    promise->set_value();
                } else {
                    promise->set_value(task());
                }
            } catch (...) { promise->set_exception(std::current_exception()); }
        });
        if (deadline != OperationTime::max() && future.wait_until(deadline) != std::future_status::ready) {
            int queued = 0;
            // A queued task may capture references into the caller's stack. Mark
            // it cancelled before returning, so the executor never invokes it.
            if (state->compare_exchange_strong(queued, 2)) throw OperationTimedOut();
            // Running work must acknowledge cancellation/finish before references
            // leave scope. Native async_get uses the same absolute deadline.
        }
        return future.get();
    }

    void execute_sync(std::function<void()> task) { execute_sync<void>(std::move(task)); }

private:
    MtaManager();
    MtaManager(const MtaManager&) = delete;
    MtaManager& operator=(const MtaManager&) = delete;

    inline static thread_local bool on_mta_thread_ = false;
    std::thread mta_thread_;
    std::mutex task_mutex_;
    std::condition_variable task_cv_;
    std::queue<std::function<void()>> task_queue_;
    std::atomic<bool> running_{true};

        void mta_thread_func();
    };
}  // namespace WinRT
}  // namespace OrbBle
