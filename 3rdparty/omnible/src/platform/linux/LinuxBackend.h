#pragma once

// Language level: C++11. Self-developed Linux backend: libdbus-1 for adapter
// discovery and connection state, LE ATT socket for all GATT traffic.

#include "platform/IBleBackend.h"

namespace omnible { namespace ble {

BackendPtr CreateLinuxBackend();

} }  // namespace omnible::ble
