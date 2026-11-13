#pragma once

#include "platform/IBleBackend.h"
#include "platform/IBlePeripheral.h"

namespace orb { namespace ble {

BackendPtr CreateAndroidBackend();
PeripheralPtr CreateAndroidPeripheral(const DeviceInfo& info);

} }  // namespace orb::ble