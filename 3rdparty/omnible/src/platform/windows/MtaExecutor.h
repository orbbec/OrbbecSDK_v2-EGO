#pragma once

// Language level: C++11. See WinRtSupport.h for why the Windows backend uses WRL
// and the raw ABI headers instead of C++/WinRT.

#include "platform/windows/WinRtSupport.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <type_traits>
#include <utility>

namespace omnible { namespace ble { namespace windows {

// Runs every WinRT call on one dedicated multi-threaded apartment (MTA) thread.
// Windows BLE objects are apartment-affine: creating, using and closing them must
// happen on the apartment that owns them. Serializing on one thread also mirrors
// the baseline behaviour that owned operations never interleave on one device.
class MtaExecutor {
public:
    static MtaExecutor& Instance();

    // Executes `function` on the MTA thread and returns its result. A call made
    // from the MTA thread runs inline so nested helpers do not deadlock. When the
    // caller has an absolute deadline, a task still queued at that deadline is
    // discarded before it can touch a caller-owned reference.
    template <typename Function>
    auto Execute(Function function) -> decltype(function()) {
        typedef decltype(function()) Result;
        if (IsMtaThread()) {
            CheckDeadline();
            return function();
        }

        std::shared_ptr<std::promise<Result> > promise = std::make_shared<std::promise<Result> >();
        std::future<Result> future = promise->get_future();
        std::shared_ptr<std::atomic<int> > state = std::make_shared<std::atomic<int> >(0);
        const Clock::time_point deadline = CurrentDeadline();

        Submit([promise, state, function, deadline]() {
            int expected = 0;
            if (!state->compare_exchange_strong(expected, 1)) return;
            try {
                DeadlineScope scope(deadline);
                CheckDeadline();
                TaskRunner<Result>::Run(promise, function);
            } catch (...) {
                promise->set_exception(std::current_exception());
            }
        });

        if (deadline != Clock::time_point::max() && future.wait_until(deadline) != std::future_status::ready) {
            int expected = 0;
            if (state->compare_exchange_strong(expected, 2))
                throw BleError(ErrorCode::Timeout, "Windows BLE operation deadline expired while queued.");
            // The task already started and may hold references into the caller's
            // frame; it must finish before this function returns.
        }
        return future.get();
    }

private:
    MtaExecutor();
    ~MtaExecutor();
    MtaExecutor(const MtaExecutor&) = delete;
    MtaExecutor& operator=(const MtaExecutor&) = delete;

    void Submit(std::function<void()> task);
    void Shutdown();
    void ThreadMain();
    static bool IsMtaThread();

    template <typename Result>
    struct TaskRunner {
        template <typename Function>
        static void Run(const std::shared_ptr<std::promise<Result> >& promise, Function function) {
            promise->set_value(function());
        }
    };

    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::queue<std::function<void()> > queue_;
    std::atomic<bool> running_;
};

template <>
struct MtaExecutor::TaskRunner<void> {
    template <typename Function>
    static void Run(const std::shared_ptr<std::promise<void> >& promise, Function function) {
        function();
        promise->set_value();
    }
};

} } }  // namespace omnible::ble::windows