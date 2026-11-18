#include "session/OperationBudget.h"

#include <algorithm>

namespace omnible { namespace ble {
namespace {
thread_local BudgetTimePoint g_operation_deadline = BudgetTimePoint::max();
}  // namespace

BudgetTimePoint OperationBudget::Current() noexcept { return g_operation_deadline; }

void OperationBudget::SetCurrent(BudgetTimePoint deadline) noexcept { g_operation_deadline = deadline; }

std::chrono::milliseconds OperationBudget::Remaining() noexcept {
    const BudgetTimePoint deadline = g_operation_deadline;
    if (deadline == BudgetTimePoint::max()) return std::chrono::milliseconds::max();
    const BudgetTimePoint now = BudgetClock::now();
    if (now >= deadline) return std::chrono::milliseconds::zero();
    return std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
}

bool OperationBudget::Expired() noexcept {
    const BudgetTimePoint deadline = g_operation_deadline;
    return deadline != BudgetTimePoint::max() && BudgetClock::now() >= deadline;
}

ScopedOperationBudget::ScopedOperationBudget(BudgetTimePoint deadline) noexcept
    : previous_(g_operation_deadline) {
    g_operation_deadline = std::min(previous_, deadline);
}

ScopedOperationBudget::~ScopedOperationBudget() noexcept { g_operation_deadline = previous_; }

ScopedCleanupBudget::ScopedCleanupBudget() noexcept : previous_(g_operation_deadline) {
    g_operation_deadline = BudgetTimePoint::max();
}

ScopedCleanupBudget::~ScopedCleanupBudget() noexcept { g_operation_deadline = previous_; }

} }  // namespace omnible::ble
