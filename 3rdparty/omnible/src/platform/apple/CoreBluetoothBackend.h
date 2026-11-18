#pragma once

// Language level: C++11. macOS/iOS CoreBluetooth native backend.
//
// The public interface never exposes CoreBluetooth objects. The adapter owns
// the CBCentralManager; each ApplePeripheral weak-references the adapter and
// holds a strong CBPeripheral reference, so a scan result stays usable after
// the discovery callback returns.

#include "platform/IBleBackend.h"
#include "platform/IBlePeripheral.h"

namespace omnible { namespace ble {

BackendPtr CreateAppleBackend();

} }  // namespace omnible::ble