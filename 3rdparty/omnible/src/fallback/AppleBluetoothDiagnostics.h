#pragma once

#if defined(__APPLE__)
namespace OmniBle::ApplePlatform {

enum class BluetoothAuthorization : int {
    Unknown = -1,
    NotDetermined = 0,
    Restricted = 1,
    Denied = 2,
    AllowedAlways = 3,
};

enum class BluetoothManagerState : int {
    Unknown = 0,
    Resetting = 1,
    Unsupported = 2,
    Unauthorized = 3,
    PoweredOff = 4,
    PoweredOn = 5,
};

struct BluetoothAvailabilityDiagnostics {
    BluetoothAuthorization authorization = BluetoothAuthorization::Unknown;
    BluetoothManagerState state = BluetoothManagerState::Unknown;
};

BluetoothAvailabilityDiagnostics QueryBluetoothAvailabilityDiagnostics();

}  // namespace OmniBle::ApplePlatform
#endif
