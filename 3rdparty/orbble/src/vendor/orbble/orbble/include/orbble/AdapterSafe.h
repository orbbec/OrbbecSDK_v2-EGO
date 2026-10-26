#pragma once

#include <orbble/export.h>

#include <orbble/Adapter.h>
#include <orbble/PeripheralSafe.h>
#include <memory>
#include <optional>
#include <vector>

namespace OrbBle {

namespace Safe {

/**
 * Wrapper around the Adapter class that provides a noexcept interface.
 *
 * We use instances of this class directly and not through shared_ptr because
 * this is just a wrapper around the Adapter class, which is already managed by
 * shared_ptr.
 */
class ORBBLE_EXPORT Adapter {
  public:
    Adapter(OrbBle::Adapter& adapter);
    Adapter(OrbBle::Adapter&& adapter);
    virtual ~Adapter() = default;

    std::optional<std::string> identifier() noexcept;
    std::optional<BluetoothAddress> address() noexcept;

    bool scan_start() noexcept;
    bool scan_stop() noexcept;
    bool scan_for(int timeout_ms) noexcept;
    std::optional<bool> scan_is_active() noexcept;
    std::optional<std::vector<OrbBle::Safe::Peripheral>> scan_get_results() noexcept;

    bool set_callback_on_scan_start(std::function<void()> on_scan_start) noexcept;
    bool set_callback_on_scan_stop(std::function<void()> on_scan_stop) noexcept;
    bool set_callback_on_scan_updated(std::function<void(OrbBle::Safe::Peripheral)> on_scan_updated) noexcept;
    bool set_callback_on_scan_found(std::function<void(OrbBle::Safe::Peripheral)> on_scan_found) noexcept;

    std::optional<std::vector<OrbBle::Safe::Peripheral>> get_paired_peripherals() noexcept;

    static std::optional<bool> bluetooth_enabled() noexcept;
    static std::optional<std::vector<OrbBle::Safe::Adapter>> get_adapters() noexcept;

    /**
     * Cast to the underlying adapter object.
     */
    operator OrbBle::Adapter() const noexcept;

  protected:
    OrbBle::Adapter internal_;
};

}  // namespace Safe

}  // namespace OrbBle
