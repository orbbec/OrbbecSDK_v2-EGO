#pragma once

#include "OmniBlePropertyProtocol.hpp"
#include "OmniBleVendorDataPort.hpp"

#include <memory>
#include <string>

namespace libobsensor {
namespace omnible_property {

class OmniBlePropertyExecutor {
public:
    OmniBlePropertyExecutor(std::shared_ptr<OmniBleVendorDataPort> port, uint16_t *nextRequestId = nullptr);

    OmniBleStatus execute(uint16_t opcode, uint32_t propertyId, const uint8_t *payload, size_t payloadSize, std::vector<uint8_t> *response,
                          OmniBleProtocolResponseInfo *responseInfo, std::string *error);

private:
    uint16_t allocateRequestId();

    std::shared_ptr<OmniBleVendorDataPort> port_;
    uint16_t                              *nextRequestId_      = nullptr;
    uint16_t                               localNextRequestId_ = 1;
};

}  // namespace omnible_property
}  // namespace libobsensor
