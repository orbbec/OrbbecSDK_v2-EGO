// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "VendorPropertyAccessor.hpp"
#include "exception/ObException.hpp"
#include "logger/Logger.hpp"
#include "protocol/Protocol.hpp"
#include "property/InternalProperty.hpp"  // OB_PROP_DEVICE_RESET_BOOL

#include <algorithm>
#include <iomanip>
#include <limits>
#include <sstream>

namespace libobsensor {

const uint32_t DEFAULT_CMD_MAX_DATA_SIZE = 768;
const size_t   DEFAULT_CMD_BUFFER_SIZE   = OB_PATH_MAX + 16;
const int      IO_ERROR_MAX_RETRIES      = 3;  // max retries on HP_STATUS_DEVICE_RESPONSE_IO_ERROR

static bool isVendorCmdDebugOpcode(uint16_t opcode) {
    return opcode == protocol::OPCODE_GET_STRUCTURE_DATA_V1_1 || opcode == protocol::OPCODE_SET_STRUCTURE_DATA_V1_1
           || opcode == protocol::OPCODE_INIT_READ_STRUCT_DATA_LIST_V1_1 || opcode == protocol::OPCODE_READ_STRUCT_DATA_LIST_V1_1
           || opcode == protocol::OPCODE_FINISH_READ_STRUCT_DATA_LIST_V1_1;
}

static uint16_t getReqOpcode(const uint8_t *reqData, uint16_t reqDataSize) {
    if(reqData == nullptr || reqDataSize < sizeof(protocol::ReqHeader)) {
        return 0xffff;
    }
    return reinterpret_cast<const protocol::ReqHeader *>(reqData)->opcode;
}

static std::string protocolBytesToHex(const uint8_t *data, size_t size, size_t maxBytes = 64) {
    std::ostringstream oss;
    size_t            limit = size < maxBytes ? size : maxBytes;
    for(size_t i = 0; i < limit; ++i) {
        oss << std::hex << std::setfill('0') << std::setw(2) << static_cast<int>(data[i]);
        if(i + 1 < limit) {
            oss << ' ';
        }
    }
    if(size > limit) {
        oss << "...(" << std::dec << size << " bytes total)";
    }
    return oss.str();
}

static void logVendorCmdRequest(uint32_t propertyId, const uint8_t *reqData, uint16_t reqDataSize) {
    if(reqData == nullptr || reqDataSize < sizeof(protocol::ReqHeader)) {
        return;
    }
    auto *req = reinterpret_cast<const protocol::ReqHeader *>(reqData);
    if(!isVendorCmdDebugOpcode(req->opcode)) {
        return;
    }

    std::string payloadHex = protocolBytesToHex(reqData + sizeof(protocol::ReqHeader), reqDataSize - sizeof(protocol::ReqHeader));
    if(req->opcode == protocol::OPCODE_READ_STRUCT_DATA_LIST_V1_1 && reqDataSize >= sizeof(protocol::GetStructureDataListReq)) {
        auto *listReq = reinterpret_cast<const protocol::GetStructureDataListReq *>(reqData);
        LOG_DEBUG("Vendor cmd TX: propertyId={}, opcode={}(0x{:02x}) READ_STRUCT_DATA_LIST, magic=0x{:04x}, sizeInHalfWords={}, requestId={}, offset={}, "
                  "size={}, reqSize={}, payloadHex=[{}]",
                  propertyId, req->opcode, req->opcode, req->magic, req->sizeInHalfWords, req->requestId, listReq->offset, listReq->size, reqDataSize,
                  payloadHex);
    }
    else if(req->opcode == protocol::OPCODE_INIT_READ_STRUCT_DATA_LIST_V1_1) {
        LOG_DEBUG("Vendor cmd TX: propertyId={}, opcode={}(0x{:02x}) INIT_READ_STRUCT_DATA_LIST, magic=0x{:04x}, sizeInHalfWords={}, requestId={}, "
                  "reqSize={}, payloadHex=[{}]",
                  propertyId, req->opcode, req->opcode, req->magic, req->sizeInHalfWords, req->requestId, reqDataSize, payloadHex);
    }
    else if(req->opcode == protocol::OPCODE_FINISH_READ_STRUCT_DATA_LIST_V1_1) {
        LOG_DEBUG("Vendor cmd TX: propertyId={}, opcode={}(0x{:02x}) FINISH_READ_STRUCT_DATA_LIST, magic=0x{:04x}, sizeInHalfWords={}, requestId={}, "
                  "reqSize={}, payloadHex=[{}]",
                  propertyId, req->opcode, req->opcode, req->magic, req->sizeInHalfWords, req->requestId, reqDataSize, payloadHex);
    }
    else {
        LOG_DEBUG("Vendor cmd TX: propertyId={}, opcode={}(0x{:02x}), magic=0x{:04x}, sizeInHalfWords={}, requestId={}, reqSize={}, payloadHex=[{}]",
                  propertyId, req->opcode, req->opcode, req->magic, req->sizeInHalfWords, req->requestId, reqDataSize, payloadHex);
    }
}

static void logVendorCmdResp(uint32_t propertyId, uint16_t reqOpcode, const uint8_t *respData, uint16_t respDataSize) {
    if(!isVendorCmdDebugOpcode(reqOpcode)) {
        return;
    }

    if(respData == nullptr || respDataSize < sizeof(protocol::RespHeader)) {
        LOG_DEBUG("Vendor cmd RX: propertyId={}, opcode={}(0x{:02x}), respSize={}, hex=[{}]", propertyId, reqOpcode, reqOpcode, respDataSize,
                  protocolBytesToHex(respData, respDataSize));
        return;
    }

    auto       *resp    = reinterpret_cast<const protocol::RespHeader *>(respData);
    std::string respHex = protocolBytesToHex(respData, respDataSize);

    if(reqOpcode == protocol::OPCODE_GET_STRUCTURE_DATA_V1_1 && respDataSize >= sizeof(protocol::GetStructureDataRespV1_1)) {
        auto   *structResp = reinterpret_cast<const protocol::GetStructureDataRespV1_1 *>(respData);
        int16_t dataSize   = protocol::getStructureDataSizeV1_1(structResp);
        LOG_DEBUG("Vendor cmd RX: propertyId={}, opcode={}(0x{:02x}) GET_STRUCTURE_DATA_V1_1, magic=0x{:04x}, sizeInHalfWords={}, requestId={}, "
                  "errorCode=0x{:04x}, cmdVer={}, dataSize={}, respSize={}, hex=[{}]",
                  propertyId, reqOpcode, reqOpcode, resp->magic, resp->sizeInHalfWords, resp->requestId, resp->errorCode, structResp->cmdVer, dataSize,
                  respDataSize, respHex);
        return;
    }

    if(reqOpcode == protocol::OPCODE_INIT_READ_STRUCT_DATA_LIST_V1_1 && respDataSize >= sizeof(protocol::StartGetStructureDataListResp)) {
        auto *startResp = reinterpret_cast<const protocol::StartGetStructureDataListResp *>(respData);
        LOG_DEBUG("Vendor cmd RX: propertyId={}, opcode={}(0x{:02x}) INIT_READ_STRUCT_DATA_LIST, magic=0x{:04x}, sizeInHalfWords={}, requestId={}, "
                  "errorCode=0x{:04x}, cmdVer={}, dataSize={}, respSize={}, hex=[{}]",
                  propertyId, reqOpcode, reqOpcode, resp->magic, resp->sizeInHalfWords, resp->requestId, resp->errorCode, startResp->cmdVer,
                  startResp->dataSize, respDataSize, respHex);
        return;
    }

    if(reqOpcode == protocol::OPCODE_READ_STRUCT_DATA_LIST_V1_1) {
        uint32_t payloadSize = respDataSize > sizeof(protocol::RespHeader) ? respDataSize - sizeof(protocol::RespHeader) : 0;
        LOG_DEBUG("Vendor cmd RX: propertyId={}, opcode={}(0x{:02x}) READ_STRUCT_DATA_LIST, magic=0x{:04x}, sizeInHalfWords={}, requestId={}, "
                  "errorCode=0x{:04x}, payloadSize={}, respSize={}, hex=[{}]",
                  propertyId, reqOpcode, reqOpcode, resp->magic, resp->sizeInHalfWords, resp->requestId, resp->errorCode, payloadSize, respDataSize,
                  respHex);
        return;
    }

    if(reqOpcode == protocol::OPCODE_FINISH_READ_STRUCT_DATA_LIST_V1_1) {
        LOG_DEBUG("Vendor cmd RX: propertyId={}, opcode={}(0x{:02x}) FINISH_READ_STRUCT_DATA_LIST, magic=0x{:04x}, sizeInHalfWords={}, requestId={}, "
                  "errorCode=0x{:04x}, respSize={}, hex=[{}]",
                  propertyId, reqOpcode, reqOpcode, resp->magic, resp->sizeInHalfWords, resp->requestId, resp->errorCode, respDataSize, respHex);
        return;
    }

    LOG_DEBUG("Vendor cmd RX: propertyId={}, opcode={}(0x{:02x}), magic=0x{:04x}, sizeInHalfWords={}, requestId={}, errorCode=0x{:04x}, respSize={}, "
              "hex=[{}]",
              propertyId, reqOpcode, reqOpcode, resp->magic, resp->sizeInHalfWords, resp->requestId, resp->errorCode, respDataSize, respHex);
}

VendorPropertyAccessor::VendorPropertyAccessor(IDevice *owner, const std::shared_ptr<ISourcePort> &backend)
    : owner_(owner),
      backend_(backend),
      recvData_(DEFAULT_CMD_BUFFER_SIZE),
      sendData_(DEFAULT_CMD_BUFFER_SIZE),
      rawdataTransferPacketSize_(DEFAULT_CMD_MAX_DATA_SIZE),
      structListDataTransferPacketSize_(DEFAULT_CMD_MAX_DATA_SIZE) {
    auto port = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    if(!port) {
        THROW_INVALID_PARAM_EXCEPTION("VendorPropertyAccessor backend must be IVendorDataPort");
    }
}

void VendorPropertyAccessor::setRawdataTransferPacketSize(uint32_t size) {
    rawdataTransferPacketSize_ = size;
}

void VendorPropertyAccessor::setStructListDataTransferPacketSize(uint32_t size) {
    structListDataTransferPacketSize_ = size;
}

void VendorPropertyAccessor::setPropertyValue(uint32_t propertyId, const OBPropertyValue &value) {
    std::lock_guard<std::mutex> lock(mutex_);
    clearBuffers();
    auto req = protocol::initSetPropertyReq(sendData_.data(), propertyId, value.intValue);

    auto     port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    uint16_t respDataSize = 0;
    executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &respDataSize, propertyId);
}

void VendorPropertyAccessor::getPropertyValue(uint32_t propertyId, OBPropertyValue *value) {
    std::lock_guard<std::mutex> lock(mutex_);
    clearBuffers();
    auto req = protocol::initGetPropertyReq(sendData_.data(), propertyId);

    uint16_t respDataSize = 0;
    auto     port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &respDataSize, propertyId);

    auto resp       = protocol::parseGetPropertyResp(recvData_.data(), respDataSize);
    value->intValue = resp->data.cur;
}

void VendorPropertyAccessor::getPropertyRange(uint32_t propertyId, OBPropertyRange *range) {
    std::lock_guard<std::mutex> lock(mutex_);
    clearBuffers();
    auto req = protocol::initGetPropertyReq(sendData_.data(), propertyId);

    uint16_t respDataSize = 0;
    auto     port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &respDataSize, propertyId);

    auto resp            = protocol::parseGetPropertyResp(recvData_.data(), respDataSize);
    range->cur.intValue  = resp->data.cur;
    range->max.intValue  = resp->data.max;
    range->min.intValue  = resp->data.min;
    range->step.intValue = resp->data.step;
    range->def.intValue  = resp->data.def;
}

void VendorPropertyAccessor::setStructureData(uint32_t propertyId, const std::vector<uint8_t> &data) {
    std::lock_guard<std::mutex> lock(mutex_);
    clearBuffers();
    auto req = protocol::initSetStructureDataReq(sendData_.data(), propertyId, data.data(), static_cast<uint16_t>(data.size()));

    uint16_t respDataSize = 0;
    auto     port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    uint16_t reqDataSize  = static_cast<uint16_t>(sizeof(*req) + data.size() - 1);
    executeAndCheck(port, sendData_.data(), reqDataSize, recvData_.data(), &respDataSize, propertyId);
}

std::vector<uint8_t> VendorPropertyAccessor::getStructureData(uint32_t propertyId, utils::TransferTiming *timing) {
    std::lock_guard<std::mutex> lock(mutex_);
    clearBuffers();
    auto req = protocol::initGetStructureDataReq(sendData_.data(), propertyId);

    uint16_t respDataSize    = 0;
    auto     port            = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    uint16_t expectedRespLen = (propertyId == OB_STRUCT_DEVICE_TIME) ? 32 : 0;  // TODO: optimized for GMSL device to reduce data transfer
    auto     res             = executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &respDataSize, propertyId, expectedRespLen, timing);

    auto resp              = protocol::parseGetStructureDataResp(recvData_.data(), respDataSize);
    auto structureDataSize = protocol::getStructureDataSize(resp);
    if(structureDataSize <= 0) {
        res.statusCode    = protocol::HP_STATUS_DEVICE_RESPONSE_DATA_SIZE_ERROR;
        res.respErrorCode = protocol::HP_RESP_ERROR_UNKNOWN;
        res.msg           = "get structure data return data size invalid";
        protocol::checkStatus(propertyId, res);
    }
    std::vector<uint8_t> outputData(structureDataSize);
    memcpy(outputData.data(), resp->data, structureDataSize);
    return outputData;
}

void VendorPropertyAccessor::getRawData(uint32_t propertyId, GetDataCallback callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    clearBuffers();
    OBDataTranState tranState = DATA_TRAN_STAT_TRANSFERRING;
    OBDataChunk     dataChunk = { sendData_.data(), 0, 0, 0 };
    uint32_t        dataSize;

    // init
    {
        clearBuffers();
        auto     req          = protocol::initGetRawDataLengthReq(sendData_.data(), propertyId, 0);
        uint16_t respDataSize = 64;
        auto     port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
        executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &respDataSize, propertyId);
        auto resp = protocol::parseGetRawDataLengthResp(recvData_.data(), respDataSize);
        dataSize  = resp->dataSize;
    }

    // get raw data in packet size
    for(uint32_t packetOffset = 0; packetOffset < dataSize; packetOffset += rawdataTransferPacketSize_) {
        uint32_t packetLen = std::min(rawdataTransferPacketSize_, dataSize - packetOffset);
        clearBuffers();
        auto     req          = protocol::initReadRawDataReq(sendData_.data(), propertyId, packetOffset, packetLen);
        uint16_t respDataSize = 1024;
        auto     port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
        executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &respDataSize, propertyId);

        if(callback) {
            dataChunk.data         = recvData_.data() + sizeof(protocol::RespHeader);
            dataChunk.size         = packetLen;
            dataChunk.offset       = packetOffset;
            dataChunk.fullDataSize = dataSize;
            callback(tranState, &dataChunk);
        }
    }

    // finish
    {
        clearBuffers();
        auto     req          = protocol::initGetRawDataLengthReq(sendData_.data(), propertyId, 1);
        uint16_t respDataSize = 64;
        auto     port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
        executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &respDataSize, propertyId);
    }
    dataChunk.data         = nullptr;
    dataChunk.size         = 0;
    dataChunk.offset       = dataSize;
    dataChunk.fullDataSize = dataSize;
    callback(DATA_TRAN_STAT_DONE, &dataChunk);
}

std::vector<uint8_t> VendorPropertyAccessor::getRawDataBounded(uint32_t propertyId, uint32_t maxResponseSize,
                                                                const std::atomic<bool> &stop) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto port = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    bool started = false;
    const auto finish = [&]() {
        clearBuffers();
        auto req = protocol::initGetRawDataLengthReq(sendData_.data(), propertyId, 1);
        uint16_t responseSize = 0;
        executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &responseSize, propertyId);
    };
    try {
        if(stop.load()) THROW_IO_EXCEPTION("USB task-list read stopped");
        clearBuffers();
        auto req = protocol::initGetRawDataLengthReq(sendData_.data(), propertyId, 0);
        uint16_t responseSize = static_cast<uint16_t>(recvData_.size());
        executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &responseSize, propertyId);
        started = true;
        const auto size = protocol::parseGetRawDataLengthResp(recvData_.data(), responseSize)->dataSize;
        if(size > maxResponseSize) THROW_INVALID_DATA_EXCEPTION("USB task-list response exceeds limit");
        std::vector<uint8_t> output(size);
        const auto packetSize = static_cast<uint32_t>((std::min)(static_cast<size_t>(rawdataTransferPacketSize_),
                                                                                recvData_.size() - sizeof(protocol::RespHeader)));
        if(packetSize == 0) THROW_INVALID_DATA_EXCEPTION("USB raw packet size is zero");
        for(uint32_t offset = 0; offset < size;) {
            if(stop.load()) THROW_IO_EXCEPTION("USB task-list read stopped");
            const auto count = (std::min)(packetSize, size - offset);
            clearBuffers();
            auto read = protocol::initReadRawDataReq(sendData_.data(), propertyId, offset, count);
            responseSize = static_cast<uint16_t>(recvData_.size());
            executeAndCheck(port, sendData_.data(), sizeof(*read), recvData_.data(), &responseSize, propertyId);
            const auto response = protocol::parseReadRawDataResp(recvData_.data(), responseSize);
            if(static_cast<size_t>(response->header.sizeInHalfWords) * 2 < count + sizeof(protocol::RespHeader::errorCode)
               || responseSize < sizeof(protocol::RespHeader) + count) THROW_INVALID_DATA_EXCEPTION("USB raw response chunk is too short");
            std::copy_n(recvData_.data() + sizeof(protocol::RespHeader), count, output.data() + offset);
            offset += count;
        }
        finish();
        started = false;
        return output;
    }
    catch(...) {
        if(started) { try { finish(); } catch(...) {} }
        throw;
    }
}

void VendorPropertyAccessor::setRawData(uint32_t propertyId, const std::vector<uint8_t> &data) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(data.size() > static_cast<size_t>((std::numeric_limits<int32_t>::max)())) {
        THROW_INVALID_PARAM_EXCEPTION("Raw data is too large");
    }
    if(data.size() % 2 != 0) {
        THROW_INVALID_PARAM_EXCEPTION("Raw data size must be even");
    }

    constexpr size_t rawDataRequestHeaderSize = sizeof(protocol::SetRawDataReq) - 1;
    if(sendData_.size() <= rawDataRequestHeaderSize) {
        THROW_INVALID_DATA_EXCEPTION("Raw data request buffer is too small");
    }
    const auto maxPacketSize = sendData_.size() - rawDataRequestHeaderSize;
    const auto packetSize = std::min<size_t>(std::min<size_t>(rawdataTransferPacketSize_, DEFAULT_CMD_MAX_DATA_SIZE), maxPacketSize) & ~size_t(1);
    if(packetSize == 0) {
        THROW_INVALID_DATA_EXCEPTION("Raw data packet size must be at least two bytes");
    }
    const auto dataSize   = static_cast<uint32_t>(data.size());
    auto       port       = std::dynamic_pointer_cast<IVendorDataPort>(backend_);

    clearBuffers();
    auto     initReq      = protocol::initWriteRawDataLengthReq(sendData_.data(), propertyId, dataSize);
    uint16_t respDataSize = 0;
    executeAndCheck(port, sendData_.data(), sizeof(*initReq), recvData_.data(), &respDataSize, propertyId);

    for(size_t offset = 0; offset < data.size(); offset += packetSize) {
        const auto chunkSize = std::min(packetSize, data.size() - offset);
        clearBuffers();
        auto req = protocol::initWriteRawDataReq(sendData_.data(), propertyId, static_cast<uint32_t>(offset), data.data() + offset,
                                                 static_cast<uint32_t>(chunkSize));
        respDataSize = 0;
        const auto reqDataSize = static_cast<uint16_t>(sizeof(*req) + chunkSize - 1);
        executeAndCheck(port, sendData_.data(), reqDataSize, recvData_.data(), &respDataSize, propertyId);
    }

    clearBuffers();
    auto finishReq = protocol::initFinishWriteRawDataReq(sendData_.data(), propertyId);
    respDataSize   = 0;
    executeAndCheck(port, sendData_.data(), sizeof(*finishReq), recvData_.data(), &respDataSize, propertyId);
}

std::vector<uint8_t> VendorPropertyAccessor::exchangeStructureData(uint32_t propertyId, const std::vector<uint8_t> &request) {
    if(request.empty() || request.size() % 2 != 0) {
        THROW_INVALID_PARAM_EXCEPTION("Structure data request must be non-empty and even-sized");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const size_t reqSize = sizeof(protocol::SetStructureDataReq) + request.size() - 1;
    if(request.size() > static_cast<size_t>((std::numeric_limits<uint16_t>::max)()) || reqSize > sendData_.size()) {
        THROW_INVALID_PARAM_EXCEPTION("Structure data request is too large");
    }

    auto port = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    clearBuffers();
    auto setReq = protocol::initSetStructureDataReq(sendData_.data(), propertyId, request.data(), static_cast<uint16_t>(request.size()));
    uint16_t responseSize = 0;
    executeAndCheck(port, sendData_.data(), static_cast<uint16_t>(sizeof(*setReq) + request.size() - 1), recvData_.data(), &responseSize, propertyId);

    clearBuffers();
    auto getReq = protocol::initGetStructureDataReq(sendData_.data(), propertyId);
    responseSize = static_cast<uint16_t>(recvData_.size());
    auto status = executeAndCheck(port, sendData_.data(), sizeof(*getReq), recvData_.data(), &responseSize, propertyId);
    auto response = protocol::parseGetStructureDataResp(recvData_.data(), responseSize);
    const auto dataSize = protocol::getStructureDataSize(response);
    constexpr size_t responseDataOffset = sizeof(protocol::GetStructureDataResp) - 1;
    if(responseSize < responseDataOffset || dataSize <= 0 || static_cast<size_t>(dataSize) > responseSize - responseDataOffset) {
        status.statusCode = protocol::HP_STATUS_DEVICE_RESPONSE_DATA_SIZE_ERROR;
        status.respErrorCode = protocol::HP_RESP_ERROR_UNKNOWN;
        status.msg = "exchange structure data response size invalid";
        protocol::checkStatus(propertyId, status);
    }
    return std::vector<uint8_t>(response->data, response->data + dataSize);
}

std::vector<uint8_t> VendorPropertyAccessor::exchangeRawData(uint32_t propertyId, const std::vector<uint8_t> &request,
                                                               uint32_t maxResponseSize) {
    if(request.size() > static_cast<size_t>((std::numeric_limits<int32_t>::max)()) || request.size() % 2 != 0) {
        THROW_INVALID_PARAM_EXCEPTION("Raw data request must be even and fit int32");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    constexpr size_t writeHeaderSize = sizeof(protocol::SetRawDataReq) - 1;
    if(sendData_.size() <= writeHeaderSize) {
        THROW_INVALID_DATA_EXCEPTION("Raw data request buffer is too small");
    }
    const size_t packetSize = std::min<size_t>(std::min<uint32_t>(rawdataTransferPacketSize_, DEFAULT_CMD_MAX_DATA_SIZE),
                                               sendData_.size() - writeHeaderSize) & ~size_t(1);
    if(packetSize == 0) {
        THROW_INVALID_DATA_EXCEPTION("Raw data packet size must be at least two bytes");
    }
    auto port = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    bool writeStarted = false;
    bool readStarted = false;
    try {
        clearBuffers();
        auto initWrite = protocol::initWriteRawDataLengthReq(sendData_.data(), propertyId, static_cast<uint32_t>(request.size()));
        uint16_t responseSize = 0;
        executeAndCheck(port, sendData_.data(), sizeof(*initWrite), recvData_.data(), &responseSize, propertyId);
        writeStarted = true;
        for(size_t offset = 0; offset < request.size(); offset += packetSize) {
            const auto chunkSize = std::min(packetSize, request.size() - offset);
            clearBuffers();
            auto write = protocol::initWriteRawDataReq(sendData_.data(), propertyId, static_cast<uint32_t>(offset), request.data() + offset,
                                                        static_cast<uint32_t>(chunkSize));
            responseSize = 0;
            executeAndCheck(port, sendData_.data(), static_cast<uint16_t>(sizeof(*write) + chunkSize - 1), recvData_.data(), &responseSize, propertyId);
        }
        clearBuffers();
        auto finishWrite = protocol::initFinishWriteRawDataReq(sendData_.data(), propertyId);
        responseSize = 0;
        // The finish request can execute the command even if its reply is lost.
        writeStarted = false;
        executeAndCheck(port, sendData_.data(), sizeof(*finishWrite), recvData_.data(), &responseSize, propertyId);

        clearBuffers();
        auto initRead = protocol::initGetRawDataLengthReq(sendData_.data(), propertyId, 0);
        responseSize = static_cast<uint16_t>(recvData_.size());
        executeAndCheck(port, sendData_.data(), sizeof(*initRead), recvData_.data(), &responseSize, propertyId);
        readStarted = true;
        const auto dataSize = protocol::parseGetRawDataLengthResp(recvData_.data(), responseSize)->dataSize;
        if(dataSize > maxResponseSize) {
            THROW_INVALID_DATA_EXCEPTION("Raw data response exceeds limit");
        }
        std::vector<uint8_t> output(dataSize);
        const auto readPacketSize = static_cast<uint32_t>(std::min<size_t>(rawdataTransferPacketSize_, recvData_.size() - sizeof(protocol::RespHeader)));
        if(readPacketSize == 0) {
            THROW_INVALID_DATA_EXCEPTION("Raw data response buffer is too small");
        }
        for(uint32_t offset = 0; offset < dataSize; offset += readPacketSize) {
            const auto chunkSize = std::min(readPacketSize, dataSize - offset);
            clearBuffers();
            auto read = protocol::initReadRawDataReq(sendData_.data(), propertyId, offset, chunkSize);
            responseSize = static_cast<uint16_t>(recvData_.size());
            executeAndCheck(port, sendData_.data(), sizeof(*read), recvData_.data(), &responseSize, propertyId);
            auto response = protocol::parseReadRawDataResp(recvData_.data(), responseSize);
            const auto responsePayloadSize = static_cast<size_t>(response->header.sizeInHalfWords) * 2 - sizeof(protocol::RespHeader::errorCode);
            if(responsePayloadSize < chunkSize || responseSize < sizeof(protocol::RespHeader) + chunkSize) {
                THROW_INVALID_DATA_EXCEPTION("Raw data response chunk size invalid");
            }
            std::memcpy(output.data() + offset, recvData_.data() + sizeof(protocol::RespHeader), chunkSize);
        }
        clearBuffers();
        auto finishRead = protocol::initGetRawDataLengthReq(sendData_.data(), propertyId, 1);
        responseSize = 0;
        executeAndCheck(port, sendData_.data(), sizeof(*finishRead), recvData_.data(), &responseSize, propertyId);
        readStarted = false;
        return output;
    }
    catch(...) {
        if(readStarted) {
            try { clearBuffers(); uint16_t s = 0; auto req = protocol::initGetRawDataLengthReq(sendData_.data(), propertyId, 1); executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &s, propertyId); }
            catch(...) {}
        }
        if(writeStarted) {
            try { clearBuffers(); uint16_t s = 0; auto req = protocol::initFinishWriteRawDataReq(sendData_.data(), propertyId); executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &s, propertyId); }
            catch(...) {}
        }
        throw;
    }
}

uint16_t VendorPropertyAccessor::getCmdVersionProtoV1_1(uint32_t propertyId) {
    std::lock_guard<std::mutex> lock(mutex_);
    clearBuffers();
    auto     req          = protocol::initGetCmdVersionReq(sendData_.data(), propertyId);
    uint16_t respDataSize = 64;
    auto     port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &respDataSize, propertyId);

    auto resp = protocol::parseGetCmdVerDataResp(recvData_.data(), respDataSize);
    return *(uint16_t *)(resp->data);
}

std::vector<uint8_t> VendorPropertyAccessor::getStructureDataProtoV1_1(uint32_t propertyId, uint16_t cmdVersion) {
    std::lock_guard<std::mutex> lock(mutex_);
    clearBuffers();

    auto     req          = protocol::initGetStructureDataReqV1_1(sendData_.data(), propertyId);
    uint16_t respDataSize = 0;
    auto     port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    auto     res          = executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &respDataSize, propertyId);

    auto resp = protocol::parseGetStructureDataRespV1_1(recvData_.data(), respDataSize);
    if(resp->cmdVer != cmdVersion) {
        res.statusCode    = protocol::HP_STATUS_DEVICE_RESPONSE_CMD_VERSION_UNMATCHED;
        res.respErrorCode = protocol::HP_RESP_ERROR_UNKNOWN;
        res.msg           = "get structure data return cmd version unmatched: " + std::to_string(resp->cmdVer) + ", expect: " + std::to_string(cmdVersion);
        protocol::checkStatus(propertyId, res);
    }

    int16_t dataSize = protocol::getStructureDataSizeV1_1(resp);
    if(dataSize <= 0) {
        res.statusCode    = protocol::HP_STATUS_DEVICE_RESPONSE_DATA_SIZE_ERROR;
        res.respErrorCode = protocol::HP_RESP_ERROR_UNKNOWN;
        res.msg           = "get structure data over protocol version 1.1 return data size invalid";
        protocol::checkStatus(propertyId, res);
    }
    std::vector<uint8_t> outputData(dataSize);
    memcpy(outputData.data(), resp->data, dataSize);
    return outputData;
}

void VendorPropertyAccessor::setStructureDataProtoV1_1(uint32_t propertyId, const std::vector<uint8_t> &data, uint16_t cmdVersion) {
    std::lock_guard<std::mutex> lock(mutex_);
    clearBuffers();
    auto     req          = protocol::initSetStructureDataReqV1_1(sendData_.data(), propertyId, cmdVersion, data.data(), static_cast<uint16_t>(data.size()));
    uint16_t respDataSize = 64;
    auto     port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    uint16_t reqDataSize  = static_cast<uint16_t>(sizeof(*req) + data.size() - 1);
    executeAndCheck(port, sendData_.data(), reqDataSize, recvData_.data(), &respDataSize, propertyId);
}

std::vector<uint8_t> VendorPropertyAccessor::getStructureDataListProtoV1_1(uint32_t propertyId, uint16_t cmdVersion) {
    std::lock_guard<std::mutex> lock(mutex_);
    uint32_t                    dataSize = 0;
    clearBuffers();
    auto     req          = protocol::initStartGetStructureDataListReq(sendData_.data(), propertyId);
    uint16_t respDataSize = 64;
    auto     port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
    auto     res          = executeAndCheck(port, sendData_.data(), sizeof(*req), recvData_.data(), &respDataSize, propertyId);

    auto resp = protocol::parseStartStructureDataListResp(recvData_.data(), respDataSize);
    if(resp->cmdVer != cmdVersion) {
        res.statusCode    = protocol::HP_STATUS_DEVICE_RESPONSE_CMD_VERSION_UNMATCHED;
        res.respErrorCode = protocol::HP_RESP_ERROR_UNKNOWN;
        res.msg           = "init get structure data list return cmd version unmatched";
        protocol::checkStatus(propertyId, res);
    }
    dataSize = resp->dataSize;
    std::vector<uint8_t> outputData(dataSize);
    {
        for(uint32_t packetOffset = 0; packetOffset < dataSize; packetOffset += structListDataTransferPacketSize_) {
            clearBuffers();  // reset request and response buffer cache
            uint32_t packetSize = std::min(structListDataTransferPacketSize_, dataSize - packetOffset);

            auto req1    = protocol::initGetStructureDataListReq(sendData_.data(), propertyId, packetOffset, packetSize);
            respDataSize = 1024;
            port         = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
            executeAndCheck(port, sendData_.data(), sizeof(*req1), recvData_.data(), &respDataSize, propertyId);
            memcpy(outputData.data() + packetOffset, recvData_.data() + sizeof(protocol::RespHeader), packetSize);
        }
    }

    {
        clearBuffers();
        auto req2 = protocol::initFinishGetStructureDataListReq(sendData_.data(), propertyId);
        executeAndCheck(port, sendData_.data(), sizeof(*req2), recvData_.data(), &respDataSize, propertyId);
    }

    protocol::checkStatus(propertyId, res);
    return outputData;
}

void VendorPropertyAccessor::setAutoRebootEnabled(bool enable) {
    autoRebootEnabled_ = enable;
}

void VendorPropertyAccessor::triggerReboot() {
    // Ensure reboot is triggered at most once per accessor instance.
    if(rebootTriggered_.exchange(true)) {
        return;
    }

    LOG_WARN("VendorPropertyAccessor: Protocol fault detected, triggering device reboot...");

    // Send OB_PROP_DEVICE_RESET_BOOL = 1 synchronously via backend_.
    // The caller is about to receive an exception, so blocking here is acceptable.
    // The response may be corrupted (same XU fault), but the send typically
    // succeeds and the device reboots; exceptions are swallowed.
    try {
        auto     port     = std::dynamic_pointer_cast<IVendorDataPort>(backend_);
        uint8_t  send[64] = {};
        uint8_t  recv[64] = {};
        uint16_t respSize = sizeof(recv);
        auto     req      = protocol::initSetPropertyReq(send, OB_PROP_DEVICE_RESET_BOOL, 1);
        auto     reqSize  = static_cast<uint16_t>(sizeof(*req));
        protocol::execute(port, send, reqSize, recv, &respSize);
    }
    catch(...) {
        // execute() threw, likely because the XU response was also corrupted.
        // The reset command may have been sent successfully; if so, the device
        // will go offline and the normal disconnect handler will deactivate it.
        LOG_WARN("VendorPropertyAccessor: reboot command threw, device may self-recover via disconnect.");
    }
}

protocol::HpStatus VendorPropertyAccessor::executeAndCheck(const std::shared_ptr<IVendorDataPort> &port, uint8_t *reqData, uint16_t reqDataSize,
                                                           uint8_t *respData, uint16_t *respDataSize, uint32_t propertyId, uint16_t expectedRespLen,
                                                           utils::TransferTiming *timing) {
    logVendorCmdRequest(propertyId, reqData, reqDataSize);
    auto res = protocol::execute(port, reqData, reqDataSize, respData, respDataSize, expectedRespLen, timing);
    logVendorCmdResp(propertyId, getReqOpcode(reqData, reqDataSize), respData, *respDataSize);

    // Only retry and trigger reboot when autoRebootEnabled_ is set (LibUVC path only).
    // V4L2 / WMF platforms never produce HP_STATUS_DEVICE_RESPONSE_IO_ERROR,
    // so this block is effectively dead on those platforms.
    if(autoRebootEnabled_ && res.statusCode == protocol::HP_STATUS_DEVICE_RESPONSE_IO_ERROR) {
        for(int retry = 0; retry < IO_ERROR_MAX_RETRIES; retry++) {
            LOG_WARN("VendorPropertyAccessor: response channel failed, retry {}/{}, propertyId: {}", retry + 1, IO_ERROR_MAX_RETRIES, propertyId);
            logVendorCmdRequest(propertyId, reqData, reqDataSize);
            res = protocol::execute(port, reqData, reqDataSize, respData, respDataSize, expectedRespLen, timing);
            logVendorCmdResp(propertyId, getReqOpcode(reqData, reqDataSize), respData, *respDataSize);
            if(res.statusCode != protocol::HP_STATUS_DEVICE_RESPONSE_IO_ERROR) {
                break;
            }
        }

        if(res.statusCode == protocol::HP_STATUS_DEVICE_RESPONSE_IO_ERROR) {
            triggerReboot();
        }
    }

    protocol::checkStatus(propertyId, res);  // throws on error; caller behavior unchanged
    return res;
}

void VendorPropertyAccessor::clearBuffers() {
    memset(recvData_.data(), 0, recvData_.size());
    memset(sendData_.data(), 0, sendData_.size());
}

IDevice *VendorPropertyAccessor::getOwner() const {
    return owner_;
}

}  // namespace libobsensor
