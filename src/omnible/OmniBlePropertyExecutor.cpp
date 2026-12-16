#include "OmniBlePropertyExecutor.hpp"

#include "../device/protocol/Protocol.hpp"

#include <stdexcept>
#include <utility>

namespace libobsensor {
namespace omnible_property {

OmniBlePropertyExecutor::OmniBlePropertyExecutor(std::shared_ptr<OmniBleVendorDataPort> port, uint16_t *nextRequestId)
    : port_(std::move(port)), nextRequestId_(nextRequestId) {}

uint16_t OmniBlePropertyExecutor::allocateRequestId() {
    uint16_t      &next = nextRequestId_ != nullptr ? *nextRequestId_ : localNextRequestId_;
    const uint16_t id   = next == 0 ? 1 : next;
    ++next;
    if(next == 0)
        next = 1;
    return id;
}

OmniBleStatus OmniBlePropertyExecutor::execute(uint16_t opcode, uint32_t propertyId, const uint8_t *payload, size_t payloadSize, std::vector<uint8_t> *response,
                                               OmniBleProtocolResponseInfo *responseInfo, std::string *error) {
    if(response == nullptr)
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    if(!port_) {
        if(error)
            *error = "BLE Property data port is not configured.";
        return OMNIBLE_STATUS_NOT_CONFIGURED;
    }
    response->clear();
    if(responseInfo != nullptr) {
        responseInfo->opcode            = 0;
        responseInfo->request_id        = 0;
        responseInfo->device_error_code = 0;
    }

    const uint16_t       requestId = allocateRequestId();
    std::vector<uint8_t> request;
    try {
        request = buildRequest(opcode, requestId, propertyId, payload, payloadSize);
    }
    catch(const std::invalid_argument &exception) {
        if(error)
            *error = exception.what();
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    std::vector<uint8_t>     rawResponse(65535, 0);
    uint16_t                 responseSize = 0;
    const protocol::HpStatus status = protocol::execute(std::static_pointer_cast<IVendorDataPort>(port_), request.data(), static_cast<uint16_t>(request.size()),
                                                        rawResponse.data(), &responseSize);
    if(responseInfo != nullptr) {
        responseInfo->opcode            = opcode;
        responseInfo->request_id        = requestId;
        responseInfo->device_error_code = status.respErrorCode;
    }
    if(status.statusCode != protocol::HP_STATUS_OK) {
        if(error)
            *error = status.msg;
        // protocol::execute reports transport exceptions as a generic control
        // transfer failure. Preserve the BLE operation status when the
        // Property Port has a more specific result such as TIMEOUT.
        if(status.statusCode == protocol::HP_STATUS_CONTROL_TRANSFER_FAILED && port_ != nullptr && port_->lastStatus() != OMNIBLE_STATUS_OK) {
            const OmniBleStatus transportStatus = port_->lastStatus();
            if(error && transportStatus == OMNIBLE_STATUS_TIMEOUT) {
                *error = "BLE Property Channel response read timed out.";
            }
            return transportStatus;
        }
        if(status.statusCode >= protocol::HP_STATUS_DEVICE_RESPONSE_ERROR && status.statusCode <= protocol::HP_STATUS_DEVICE_RESPONSE_ERROR_UNKNOWN) {
            return OMNIBLE_STATUS_REMOTE_ERROR;
        }
        if(status.statusCode == protocol::HP_STATUS_DEVICE_RESPONSE_BAD_MAGIC || status.statusCode == protocol::HP_STATUS_DEVICE_RESPONSE_WRONG_ID
           || status.statusCode == protocol::HP_STATUS_DEVICE_RESPONSE_WRONG_OPCODE || status.statusCode == protocol::HP_STATUS_DEVICE_RESPONSE_WRONG_DATA_SIZE
           || status.statusCode == protocol::HP_STATUS_DEVICE_RESPONSE_DATA_SIZE_ERROR) {
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }
        return OMNIBLE_STATUS_OPERATION_FAILED;
    }
    const size_t bodySize = static_cast<size_t>(readLe16(rawResponse.data() + 2)) * 2;
    if(bodySize < 2 || 8 + bodySize > responseSize) {
        if(error)
            *error = "Property response length is invalid.";
        return OMNIBLE_STATUS_PROTOCOL_ERROR;
    }
    response->assign(rawResponse.begin() + 10, rawResponse.begin() + 8 + bodySize);
    return OMNIBLE_STATUS_OK;
}

}  // namespace omnible_property
}  // namespace libobsensor
