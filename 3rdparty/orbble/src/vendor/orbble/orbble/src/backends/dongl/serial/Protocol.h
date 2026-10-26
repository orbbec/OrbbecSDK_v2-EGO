#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "protocol/d2h.pb.h"
#include "protocol/h2d.pb.h"

#include "ProtocolBase.h"

namespace OrbBle {
namespace Dongl {
namespace Serial {

class Protocol : public ProtocolBase {
  public:
    Protocol(const std::string& device_path);
    virtual ~Protocol();

    basic_WhoamiRsp basic_whoami();
    basic_ResetRsp basic_reset();
    basic_PowerOnRsp basic_power_on();
    basic_PowerOffRsp basic_power_off();
    basic_IsPoweredRsp basic_is_powered();

    orbble_InitRsp orbble_init();
    orbble_ScanStartRsp orbble_scan_start();
    orbble_ScanStopRsp orbble_scan_stop();
    orbble_ScanIsActiveRsp orbble_scan_is_active();
    orbble_ConnectRsp orbble_connect(orbble_BluetoothAddressType address_type, const std::string& address);
    orbble_DisconnectRsp orbble_disconnect(uint16_t conn_handle);
    orbble_ReadRsp orbble_read(uint16_t conn_handle, uint16_t handle);
    orbble_WriteRsp orbble_write(uint16_t conn_handle, uint16_t handle, orbble_WriteOperation operation, const std::vector<uint8_t>& data);
};

}  // namespace Serial
}  // namespace Dongl
}  // namespace OrbBle
