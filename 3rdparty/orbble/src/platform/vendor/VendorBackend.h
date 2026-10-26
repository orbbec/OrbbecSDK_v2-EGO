#pragma once
#include "platform/IBleBackend.h"

namespace orb::ble {
// Production factory for the transition implementation. LegacyAccess supplies
// the temporary Linux fallback bridge and baseline fixture import separately.
BackendPtr CreateVendorBackend();
}  // namespace orb::ble
