#pragma once

#include "platform/IBleBackend.h"
#include "platform/IBlePeripheral.h"

namespace omnible { namespace ble {

BackendPtr CreateAndroidBackend();
PeripheralPtr CreateAndroidPeripheral(const DeviceInfo& info);

} }  // namespace omnible::ble