#pragma once

#include "platform/IBlePeripheral.h"
#include "platform/linux/BluezMessages.h"

#include <memory>
#include <string>

namespace omnible { namespace ble {

// Builds a scan-result wrapper. It holds metadata only until Connect() runs,
// matching the baseline scan wrappers.
PeripheralPtr CreateLinuxPeripheral(const DeviceInfo& info, const std::string& device_path);

// Absolute BlueZ path for a scanned address under the adapter at `adapter_path`.
std::string BluezDevicePath(const std::string& adapter_path, const std::string& address);

} }  // namespace omnible::ble
