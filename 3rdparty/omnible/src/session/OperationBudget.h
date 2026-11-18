#pragma once

#include <chrono>

namespace omnible { namespace ble {

// One absolute deadline shared by every stage of a single public call: adapter
// enumeration, scan, connect, service discovery, read, write and subscribe all
// measure against the same budget instead of restarting their own timeout.
//
// The budget is thread local because a public entry point may run on any thread,
// including a platform delegate thread. A scope must not leak into the next
// unrelated call on the same thread, so every scope restores its predecessor.
using BudgetClock = std::chrono::steady_clock;
using BudgetTimePoint = BudgetClock::time_point;

class OperationBudget {
public:
    // The deadline in force on this thread; `BudgetTimePoint::max()` when no scope
    // is installed, which is the production default.
    static BudgetTimePoint Current() noexcept;
    static void SetCurrent(BudgetTimePoint deadline) noexcept;
    // Time left before the current deadline, clamped at zero. Unbounded budgets
    // report `milliseconds::max()`; callers that need a concrete platform wait
    // must apply their own upper bound.
    static std::chrono::milliseconds Remaining() noexcept;
    static bool Expired() noexcept;
};

// Narrows the budget for the enclosing scope. A nested scope can only shorten the
// deadline, so an inner retry cannot extend the outer call's budget.
class ScopedOperationBudget {
public:
    explicit ScopedOperationBudget(BudgetTimePoint deadline) noexcept;
    ~ScopedOperationBudget() noexcept;
    ScopedOperationBudget(const ScopedOperationBudget&) = delete;
    ScopedOperationBudget& operator=(const ScopedOperationBudget&) = delete;

private:
    BudgetTimePoint previous_;
};

// Resource release (disconnect, unsubscribe, stop scan) must still run after the
// caller's logical budget expired. Cleanup therefore runs without a business
// deadline and relies on each platform's own bounded cleanup wait instead.
class ScopedCleanupBudget {
public:
    ScopedCleanupBudget() noexcept;
    ~ScopedCleanupBudget() noexcept;
    ScopedCleanupBudget(const ScopedCleanupBudget&) = delete;
    ScopedCleanupBudget& operator=(const ScopedCleanupBudget&) = delete;

private:
    BudgetTimePoint previous_;
};

} }  // namespace omnible::ble
