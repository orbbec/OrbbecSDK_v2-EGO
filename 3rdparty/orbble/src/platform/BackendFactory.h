#pragma once
#include "platform/IBleBackend.h"

namespace orb { namespace ble {
// Build-time selection. No implicit fallback to a fake or unfinished native backend.
BackendPtr CreateBackend();
} }  // namespace orb::ble
