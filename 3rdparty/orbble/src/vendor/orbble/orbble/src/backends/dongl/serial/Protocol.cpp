#include "Protocol.h"

#include <cstring>
#include "fmt/base.h"
#include "protocol/orbble.pb.h"

using namespace OrbBle::Dongl::Serial;

Protocol::Protocol(const std::string& device_path) : ProtocolBase(device_path) {}

Protocol::~Protocol() {}

basic_WhoamiRsp Protocol::basic_whoami() {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_basic_tag;
    command.cmd.basic.which_cmd = basic_Command_whoami_tag;
    basic_WhoamiCmd whoami_cmd = basic_WhoamiCmd_init_default;
    command.cmd.basic.cmd.whoami = whoami_cmd;

    dongl_Response response = exchange(command);
    return response.rsp.basic.rsp.whoami;
}

basic_ResetRsp Protocol::basic_reset() {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_basic_tag;
    command.cmd.basic.which_cmd = basic_Command_reset_tag;
    basic_ResetCmd reset_cmd = basic_ResetCmd_init_default;
    command.cmd.basic.cmd.reset = reset_cmd;

    dongl_Response response = exchange(command);
    return response.rsp.basic.rsp.reset;
}

basic_PowerOnRsp Protocol::basic_power_on() {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_basic_tag;
    command.cmd.basic.which_cmd = basic_Command_power_on_tag;
    basic_PowerOnCmd power_on_cmd = basic_PowerOnCmd_init_default;
    command.cmd.basic.cmd.power_on = power_on_cmd;

    dongl_Response response = exchange(command);
    return response.rsp.basic.rsp.power_on;
}

basic_PowerOffRsp Protocol::basic_power_off() {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_basic_tag;
    command.cmd.basic.which_cmd = basic_Command_power_off_tag;
    basic_PowerOffCmd power_off_cmd = basic_PowerOffCmd_init_default;
    command.cmd.basic.cmd.power_off = power_off_cmd;

    dongl_Response response = exchange(command);
    return response.rsp.basic.rsp.power_off;
}

basic_IsPoweredRsp Protocol::basic_is_powered() {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_basic_tag;
    command.cmd.basic.which_cmd = basic_Command_is_powered_tag;
    basic_IsPoweredCmd is_powered_cmd = basic_IsPoweredCmd_init_default;
    command.cmd.basic.cmd.is_powered = is_powered_cmd;

    dongl_Response response = exchange(command);
    return response.rsp.basic.rsp.is_powered;
}

orbble_InitRsp Protocol::orbble_init() {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_orbble_tag;
    command.cmd.orbble.which_cmd = orbble_Command_init_tag;
    orbble_InitCmd init_cmd = orbble_InitCmd_init_default;
    command.cmd.orbble.cmd.init = init_cmd;

    dongl_Response response = exchange(command);
    return response.rsp.orbble.rsp.init;
}

orbble_ScanStartRsp Protocol::orbble_scan_start() {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_orbble_tag;
    command.cmd.orbble.which_cmd = orbble_Command_scan_start_tag;
    orbble_ScanStartCmd scan_start_cmd = orbble_ScanStartCmd_init_default;
    command.cmd.orbble.cmd.scan_start = scan_start_cmd;

    dongl_Response response = exchange(command);
    return response.rsp.orbble.rsp.scan_start;
}

orbble_ScanStopRsp Protocol::orbble_scan_stop() {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_orbble_tag;
    command.cmd.orbble.which_cmd = orbble_Command_scan_stop_tag;
    orbble_ScanStopCmd scan_stop_cmd = orbble_ScanStopCmd_init_default;
    command.cmd.orbble.cmd.scan_stop = scan_stop_cmd;

    dongl_Response response = exchange(command);
    return response.rsp.orbble.rsp.scan_stop;
}

orbble_ScanIsActiveRsp Protocol::orbble_scan_is_active() {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_orbble_tag;
    command.cmd.orbble.which_cmd = orbble_Command_scan_is_active_tag;
    orbble_ScanIsActiveCmd scan_is_active_cmd = orbble_ScanIsActiveCmd_init_default;
    command.cmd.orbble.cmd.scan_is_active = scan_is_active_cmd;

    dongl_Response response = exchange(command);
    return response.rsp.orbble.rsp.scan_is_active;
}

orbble_ConnectRsp Protocol::orbble_connect(orbble_BluetoothAddressType address_type,
                                                 const std::string& address) {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_orbble_tag;
    command.cmd.orbble.which_cmd = orbble_Command_connect_tag;
    orbble_ConnectCmd connect_cmd = orbble_ConnectCmd_init_default;
    command.cmd.orbble.cmd.connect = connect_cmd;

    command.cmd.orbble.cmd.connect.address_type = address_type;
    strncpy(command.cmd.orbble.cmd.connect.address, address.c_str(),
            sizeof(command.cmd.orbble.cmd.connect.address));

    dongl_Response response = exchange(command);
    return response.rsp.orbble.rsp.connect;
}

orbble_DisconnectRsp Protocol::orbble_disconnect(uint16_t conn_handle) {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_orbble_tag;
    command.cmd.orbble.which_cmd = orbble_Command_disconnect_tag;
    orbble_DisconnectCmd disconnect_cmd = orbble_DisconnectCmd_init_default;
    command.cmd.orbble.cmd.disconnect = disconnect_cmd;

    dongl_Response response = exchange(command);
    return response.rsp.orbble.rsp.disconnect;
}

orbble_ReadRsp Protocol::orbble_read(uint16_t conn_handle, uint16_t handle) {
    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_orbble_tag;
    command.cmd.orbble.which_cmd = orbble_Command_read_tag;
    orbble_ReadCmd read_cmd = orbble_ReadCmd_init_default;
    command.cmd.orbble.cmd.read = read_cmd;
    command.cmd.orbble.cmd.read.conn_handle = conn_handle;
    command.cmd.orbble.cmd.read.handle = handle;

    fmt::print("orbble_read: conn_handle: {}, handle: {}\n", conn_handle, handle);
    dongl_Response response = exchange(command);
    fmt::print("orbble_read: response: {}\n", response.rsp.orbble.rsp.read.ret_code);
    return response.rsp.orbble.rsp.read;
}

orbble_WriteRsp Protocol::orbble_write(uint16_t conn_handle, uint16_t handle, orbble_WriteOperation operation,
                                             const std::vector<uint8_t>& data) {
    if (data.size() > sizeof(orbble_WriteCmd_data_t::bytes)) {
        throw std::length_error("Payload exceeds maximum size of 512 bytes");
    }

    dongl_Command command = dongl_Command_init_zero;
    command.which_cmd = dongl_Command_orbble_tag;
    command.cmd.orbble.which_cmd = orbble_Command_write_tag;
    orbble_WriteCmd write_cmd = orbble_WriteCmd_init_default;
    command.cmd.orbble.cmd.write = write_cmd;
    command.cmd.orbble.cmd.write.conn_handle = conn_handle;
    command.cmd.orbble.cmd.write.handle = handle;
    command.cmd.orbble.cmd.write.op = operation;
    command.cmd.orbble.cmd.write.data.size = data.size();
    memcpy(command.cmd.orbble.cmd.write.data.bytes, data.data(), data.size());

    dongl_Response response = exchange(command);
    return response.rsp.orbble.rsp.write;
}
