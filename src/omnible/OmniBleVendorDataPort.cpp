#include "OmniBleVendorDataPort.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace libobsensor {
namespace omnible_property {

OmniBleVendorDataPort::OmniBleVendorDataPort(ExchangeCallback exchange) : exchange_(std::move(exchange)) {}

std::shared_ptr<const SourcePortInfo> OmniBleVendorDataPort::getSourcePortInfo() const {
    return {};
}

uint32_t OmniBleVendorDataPort::sendAndReceive(const uint8_t *sendData, uint32_t sendLen, uint8_t *recvData, uint32_t expectedRecvLen,
                                               utils::TransferTiming *) {
    if(sendData == nullptr || recvData == nullptr || sendLen == 0 || expectedRecvLen == 0) {
        throw std::invalid_argument("Invalid OmniBle vendor data port buffer.");
    }
    std::vector<uint8_t> response;
    lastStatus_ = exchange_ ? exchange_(sendData, sendLen, &response) : OMNIBLE_STATUS_OPERATION_FAILED;
    if(lastStatus_ != OMNIBLE_STATUS_OK) {
        throw std::runtime_error("BLE Property Channel transaction failed.");
    }
    if(response.size() > expectedRecvLen) {
        throw std::runtime_error("BLE Property Channel response exceeds the SDK buffer.");
    }
    std::copy(response.begin(), response.end(), recvData);
    return static_cast<uint32_t>(response.size());
}

}  // namespace omnible_property
}  // namespace libobsensor
