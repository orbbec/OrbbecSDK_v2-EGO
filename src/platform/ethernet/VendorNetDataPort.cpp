// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "VendorNetDataPort.hpp"

#include "utils/Utils.hpp"
#include "logger/Logger.hpp"
#include "exception/ObException.hpp"

namespace libobsensor {
#define OB_VENDOR_CMD_RECV_LEN 1024
VendorNetDataPort::VendorNetDataPort(std::shared_ptr<const NetSourcePortInfo> portInfo) : portInfo_(portInfo) {
    auto noConstPortInfo = std::const_pointer_cast<const NetSourcePortInfo>(portInfo);
    tcpClient_ = std::make_shared<VendorTCPClient>(noConstPortInfo->localAddress, noConstPortInfo->localMac, noConstPortInfo->address, noConstPortInfo->port);
}

VendorNetDataPort::~VendorNetDataPort() noexcept {
    if(tcpClient_) {
        tcpClient_->flush();
        tcpClient_.reset();
    }
}

void VendorNetDataPort::setTcpTimeouts(uint32_t connectTimeoutMs, uint32_t commTimeoutMs) {
    std::lock_guard<std::mutex> lock(tcpMtx_);
    if(!tcpClient_) {
        THROW_IO_EXCEPTION("VendorNetDataPort TCP client is not initialized");
    }
    tcpClient_->setTimeouts(connectTimeoutMs, commTimeoutMs);
}

uint32_t VendorNetDataPort::sendAndReceive(const uint8_t *sendData, uint32_t sendLen, uint8_t *recvData, uint32_t exceptedRecvLen,
                                           utils::TransferTiming *timing) {
    utils::unusedVar(exceptedRecvLen);

    std::lock_guard<std::mutex> lock(tcpMtx_);
    {
        tcpClient_->write(sendData, sendLen, timing ? &timing->send : nullptr);
        int recvd = tcpClient_->read(recvData, OB_VENDOR_CMD_RECV_LEN, timing ? &timing->recv : nullptr);
        if(recvd == 0) {
            LOG_WARN("Network control receive timed out: addr={}, port={}; reconnecting without resending current request",
                     portInfo_->address, portInfo_->port);
            // Isolate late responses on the old connection before ending this request.
            tcpClient_->socketReconnect();
            // A normal IO exception stops protocol::execute() without resending.
            THROW_IO_EXCEPTION("Network control receive timed out");
        }
        if(recvd < 0) {
            LOG_ERROR("Failed to read data from tcp client, error_code: {}", recvd);
            return 0;
        }
        return static_cast<uint32_t>(recvd);
    }
}

std::shared_ptr<const SourcePortInfo> VendorNetDataPort::getSourcePortInfo() const {
    return portInfo_;
}

}  // namespace libobsensor
