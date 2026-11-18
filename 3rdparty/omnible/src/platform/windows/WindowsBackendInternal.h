#pragma once

// Language level: C++11. Internal factory shared by the Windows backend's scan
// adapter (which produces scan results) and the peripheral implementation.

#include "platform/IBlePeripheral.h"

namespace omnible { namespace ble {

// Builds a lightweight peripheral for one scanned device. It acquires no native
// handle until Connect() is called, mirroring the baseline scan wrappers.
PeripheralPtr CreateWindowsPeripheral(const DeviceInfo& info);

} }  // namespace omnible::ble