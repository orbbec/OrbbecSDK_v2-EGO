#pragma once

// Language level: C++11. Windows native backend built on WRL and the raw ABI.

#include "platform/IBleBackend.h"

namespace omnible { namespace ble {

// Creates the self-developed Windows backend. Unlike the vendor adapter this
// implementation owns no third-party header or library.
BackendPtr CreateWindowsBackend();

} }  // namespace omnible::ble