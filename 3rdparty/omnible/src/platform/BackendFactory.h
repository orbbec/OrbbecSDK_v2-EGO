#pragma once
#include "platform/IBleBackend.h"

namespace omnible { namespace ble {
// Build-time selection. No implicit fallback to a fake or unfinished native backend.
BackendPtr CreateBackend();
} }  // namespace omnible::ble
