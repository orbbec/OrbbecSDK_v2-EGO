#pragma once

#include "platform/IBleAdapter.h"
#include <orbble/Peripheral.h>

namespace orb::ble {
// Only offline baseline fixtures may import raw peripherals into the bridge.
PeripheralPtr WrapVendorPeripheral(OrbBle::Peripheral peripheral);

#if defined(__linux__) && !defined(__ANDROID__)
// Temporary escape hatch for src/fallback's original BlueZ fallbacks. Never use
// from protocol/session or expose native handles on the platform interfaces.
void* VendorPeripheralUnderlying(const PeripheralPtr& peripheral);
void* VendorAdapterUnderlying(const AdapterPtr& adapter);
#endif
}  // namespace orb::ble
