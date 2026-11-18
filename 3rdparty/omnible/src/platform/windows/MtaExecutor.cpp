#include "platform/windows/MtaExecutor.h"

namespace omnible { namespace ble { namespace windows {
namespace {

thread_local bool g_on_mta_thread = false;

struct ApartmentScope {
    ApartmentScope() {
        // A dedicated thread starts with no apartment. RPC_E_CHANGED_MODE only
        // happens if something initialized it first, which this thread never does.
        const HRESULT result = ::RoInitialize(RO_INIT_MULTITHREADED);
        if (FAILED(result) && result != RPC_E_CHANGED_MODE)
            throw BleError(ErrorCode::BluetoothUnavailable, "Windows MTA initialisation failed. " + HResultText(result));
    }
    ~ApartmentScope() { ::RoUninitialize(); }
};

}  // namespace

MtaExecutor& MtaExecutor::Instance() {
    static MtaExecutor executor;
    return executor;
}

MtaExecutor::MtaExecutor() : running_(true) {
    // ThreadMain initialises the apartment before it dequeues anything, so the
    // first submitted task is guaranteed to run with RoInitialize completed.
    thread_ = std::thread(&MtaExecutor::ThreadMain, this);
}

MtaExecutor::~MtaExecutor() { Shutdown(); }

void MtaExecutor::Submit(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_.load()) throw BleError(ErrorCode::NotSupported, "Windows MTA executor is stopped.");
        queue_.push(std::move(task));
    }
    ready_.notify_one();
}

void MtaExecutor::Shutdown() {
    if (!running_.exchange(false)) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ready_.notify_all();
    }
    if (thread_.joinable()) thread_.join();
}

bool MtaExecutor::IsMtaThread() { return g_on_mta_thread; }

void MtaExecutor::ThreadMain() {
    ApartmentScope apartment;
    g_on_mta_thread = true;
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            ready_.wait(lock, [this] { return !queue_.empty() || !running_.load(); });
            if (!running_.load() && queue_.empty()) break;
            task = std::move(queue_.front());
            queue_.pop();
        }
        try {
            task();
        } catch (...) {
            // A callback must never unwind through the Windows BLE stack or stop
            // the executor; the promise already carries the exception.
        }
    }
    g_on_mta_thread = false;
}

} } }  // namespace omnible::ble::windows