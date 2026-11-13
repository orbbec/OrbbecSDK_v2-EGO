#include "platform/BackendFactory.h"

#if defined(ORBBLE_HAS_NATIVE_BACKEND) && defined(_WIN32)
#include "platform/windows/WindowsBackend.h"
#endif
#if defined(ORBBLE_HAS_NATIVE_BACKEND) && defined(__linux__) && !defined(__ANDROID__)
#include "platform/linux/LinuxBackend.h"
#endif
#if defined(ORBBLE_HAS_NATIVE_BACKEND) && defined(__ANDROID__)
#include "platform/android/AndroidBackend.h"
#endif
#if defined(ORBBLE_HAS_NATIVE_BACKEND) && defined(__APPLE__)
#include "platform/apple/CoreBluetoothBackend.h"
#endif

namespace orb { namespace ble {
// The backend is chosen at compile time from the platform target that CMake
// selected. There is no run-time probe and no fallback to another implementation:
// a product that was configured for a backend without an implementation fails the
// configure instead of silently degrading.
BackendPtr CreateBackend() {
#if defined(ORBBLE_HAS_NATIVE_BACKEND) && defined(_WIN32)
    return CreateWindowsBackend();
#elif defined(ORBBLE_HAS_NATIVE_BACKEND) && defined(__linux__) && !defined(__ANDROID__)
    return CreateLinuxBackend();
#elif defined(ORBBLE_HAS_NATIVE_BACKEND) && defined(__ANDROID__)
    return CreateAndroidBackend();
#elif defined(ORBBLE_HAS_NATIVE_BACKEND) && defined(__APPLE__)
    return CreateAppleBackend();
#else
    throw BleError(ErrorCode::NotSupported,
                   "No production BLE backend compiled; inject a backend for offline checks.");
#endif
}
} }  // namespace orb::ble