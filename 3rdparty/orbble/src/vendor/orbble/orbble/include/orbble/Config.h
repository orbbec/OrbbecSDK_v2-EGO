#pragma once
#include <chrono>
#include <orbble/export.h>

//clang-format off
namespace OrbBle {
/**
 * @namespace OrbBle::Config
 * @brief Configuration options for OrbBle.
 *
 * @note All configuration values must be set prior to any other interaction with a OrbBle component.
 *       Changes made after an adapter has been retrieved may not take effect or could lead to undefined behavior.
 */
namespace Config {
namespace OrbBluez {
    extern ORBBLE_EXPORT bool use_legacy_bluez_backend;
    extern ORBBLE_EXPORT bool use_system_bus; // NOTE: This is only available in the new Bluez backend.
    extern ORBBLE_EXPORT std::chrono::steady_clock::duration connection_timeout;
    extern ORBBLE_EXPORT std::chrono::steady_clock::duration disconnection_timeout;

    static void reset() {
        use_legacy_bluez_backend = false;
        use_system_bus = true;
        connection_timeout = std::chrono::seconds(2);
        disconnection_timeout = std::chrono::seconds(1);
    }
}  // namespace OrbBluez

namespace WinRT {
    /**
     * @deprecated OrbBle uses its own MTA apartment by default. This compatibility flag will be removed in a future release.
     */
    extern ORBBLE_EXPORT bool experimental_use_own_mta_apartment;
    extern ORBBLE_EXPORT bool experimental_reinitialize_winrt_apartment_on_main_thread;
    extern ORBBLE_EXPORT bool use_deferred_disconnect;

    static void reset() {
        experimental_use_own_mta_apartment = true;
        experimental_reinitialize_winrt_apartment_on_main_thread = false;
        use_deferred_disconnect = true;
    }
}  // namespace WinRT

namespace CoreBluetooth {
    static void reset() {}
}  // namespace CoreBluetooth

namespace Android {
    enum class ConnectionPriorityRequest { DISABLED = -1, BALANCED = 0, HIGH = 1, LOW_POWER = 2, DCK = 3 };

    extern ORBBLE_EXPORT ConnectionPriorityRequest connection_priority_request;

    static void reset() { connection_priority_request = ConnectionPriorityRequest::DISABLED; }
}  // namespace Android

namespace Dongl {
    extern ORBBLE_EXPORT bool use_dongl_backend;
    extern ORBBLE_EXPORT bool auto_update;
    extern ORBBLE_EXPORT bool force_update;
    static void reset() {
        use_dongl_backend = false;
        auto_update = false;
        force_update = false;
    }
}  // namespace Dongl

namespace Base {
    static void reset_all() {
        OrbBluez::reset();
        WinRT::reset();
        CoreBluetooth::reset();
        Android::reset();
        Dongl::reset();
    }
}  // namespace Base
}  // namespace Config
}  // namespace OrbBle
//clang-format on
