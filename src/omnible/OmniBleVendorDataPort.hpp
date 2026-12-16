#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "libobsensor/h/OmniBle.h"
#include "../platform/ISourcePort.hpp"

namespace libobsensor {
namespace omnible_property {

class OmniBleVendorDataPort : public IVendorDataPort {
public:
    using ExchangeCallback = std::function<OmniBleStatus(const uint8_t *, size_t, std::vector<uint8_t> *)>;

    explicit OmniBleVendorDataPort(ExchangeCallback exchange);

    std::shared_ptr<const SourcePortInfo> getSourcePortInfo() const override;

    uint32_t sendAndReceive(const uint8_t *sendData, uint32_t sendLen, uint8_t *recvData, uint32_t expectedRecvLen, utils::TransferTiming *) override;

    OmniBleStatus lastStatus() const {
        return lastStatus_;
    }

private:
    ExchangeCallback exchange_;
    OmniBleStatus    lastStatus_ = OMNIBLE_STATUS_OK;
};

}  // namespace omnible_property
}  // namespace libobsensor
