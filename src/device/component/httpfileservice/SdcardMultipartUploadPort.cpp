// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "SdcardMultipartUploadPort.hpp"
#include "IDevice.hpp"
#include "ISdcardFileServiceManager.hpp"
#include "component/usbfileservice/UsbFileServiceManager.hpp"
#include "exception/ObException.hpp"
#include "property/InternalProperty.hpp"
#include "property/VendorPropertyAccessor.hpp"

#include <curl/curl.h>
#include <json/json.h>

#include <cstddef>
#include <deque>
#include <memory>
#include <utility>
#include <vector>

namespace libobsensor {
namespace {

constexpr char kHttpPathPrefix[] = "/api/fs/upload/multipart/";
constexpr char kUsbSubmitOp[]    = "submitBatch";
// The 32 KB USB message limit includes any alignment byte.
constexpr size_t kUsbMessageBytes   = 32000;
constexpr size_t kHttpResponseBytes = 1024 * 1024;
constexpr long   kCommandTimeoutMs  = 5000;

void requireText(const char *value, const char *message) {
    if(!value || !*value) {
        THROW_INVALID_PARAM_EXCEPTION(message);
    }
}

Json::Value encodePart(const ob_sdcard_upload_signed_part &part, uint64_t fileSize, uint32_t totalParts) {
    requireText(part.url, "Missing upload part URL");
    const auto &range = part.range;
    if(range.part_number == 0 || range.part_number > totalParts || range.length == 0 || range.offset >= fileSize || range.length > fileSize - range.offset
       || (part.method != OB_SDCARD_UPLOAD_PUT && part.method != OB_SDCARD_UPLOAD_POST) || (part.header_count && !part.headers)) {
        THROW_INVALID_PARAM_EXCEPTION("Invalid signed upload part");
    }
    Json::Value value(Json::objectValue);
    value["partNumber"] = Json::UInt(range.part_number);
    value["offset"]     = Json::UInt64(range.offset);
    value["length"]     = Json::UInt64(range.length);
    value["method"]     = part.method == OB_SDCARD_UPLOAD_PUT ? "PUT" : "POST";
    value["url"]        = part.url;
    Json::Value headers(Json::objectValue);
    for(uint32_t i = 0; i < part.header_count; ++i) {
        const auto &header = part.headers[i];
        requireText(header.name, "Missing upload request header name");
        if(!header.value || headers.isMember(header.name)) {
            THROW_INVALID_PARAM_EXCEPTION("Invalid or duplicate upload request header");
        }
        headers[header.name] = header.value;
    }
    value["headers"] = std::move(headers);
    return value;
}

Json::Value orderRequest(const char *uploadOrderId) {
    requireText(uploadOrderId, "Missing upload order ID");
    Json::Value request(Json::objectValue);
    request["uploadOrderId"] = uploadOrderId;
    return request;
}

std::string writeRequestJson(const Json::Value &request) {
    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    writer["emitUTF8"]    = true;
    return Json::writeString(writer, request);
}

ob_sdcard_upload_phase parsePhase(const std::string &phase) {
    if(phase == "staging")
        return OB_SDCARD_UPLOAD_PHASE_STAGING;
    if(phase == "queued")
        return OB_SDCARD_UPLOAD_PHASE_QUEUED;
    if(phase == "uploading")
        return OB_SDCARD_UPLOAD_PHASE_UPLOADING;
    if(phase == "readyToMerge")
        return OB_SDCARD_UPLOAD_PHASE_READY_TO_MERGE;
    if(phase == "failed")
        return OB_SDCARD_UPLOAD_PHASE_FAILED;
    if(phase == "cancelled")
        return OB_SDCARD_UPLOAD_PHASE_CANCELLED;
    return OB_SDCARD_UPLOAD_PHASE_UNKNOWN;
}

ob_sdcard_upload_part_state parsePartState(const std::string &state) {
    if(state == "pending")
        return OB_SDCARD_UPLOAD_PART_PENDING;
    if(state == "uploading")
        return OB_SDCARD_UPLOAD_PART_UPLOADING;
    if(state == "succeeded")
        return OB_SDCARD_UPLOAD_PART_SUCCEEDED;
    if(state == "failed")
        return OB_SDCARD_UPLOAD_PART_FAILED;
    if(state == "notExecuted")
        return OB_SDCARD_UPLOAD_PART_NOT_EXECUTED;
    return OB_SDCARD_UPLOAD_PART_UNKNOWN;
}

// Owns the storage behind the caller's result views.
struct UploadResult final : ob_sdcard_upload_result {
    UploadResult() : ob_sdcard_upload_result{} {}

    const char *store(std::string value) {
        strings.push_back(std::move(value));
        return strings.back().c_str();
    }

    ob_sdcard_upload_status parseStatus(const Json::Value &value) {
        if(value.isNull()) {
            return { 0, "" };
        }
        if(!value.isObject() || !value["code"].isInt() || (!value["msg"].isNull() && !value["msg"].isString())) {
            THROW_INVALID_DATA_EXCEPTION("Invalid SD-card upload status");
        }
        return { value["code"].asInt(), store(value["msg"].asString()) };
    }

    void parseQuery(const Json::Value &response, bool includeParts) {
        if(!response["totalBytes"].isUInt64() || !response["uploadedBytes"].isUInt64() || !response["totalParts"].isUInt()
           || !response["succeededParts"].isUInt() || !response["failedParts"].isUInt()) {
            THROW_INVALID_DATA_EXCEPTION("Invalid SD-card upload progress");
        }
        total_bytes     = response["totalBytes"].asUInt64();
        uploaded_bytes  = response["uploadedBytes"].asUInt64();
        total_parts     = response["totalParts"].asUInt();
        succeeded_parts = response["succeededParts"].asUInt();
        failed_parts    = response["failedParts"].asUInt();
        if(uploaded_bytes > total_bytes || succeeded_parts > total_parts || failed_parts > total_parts - succeeded_parts
           || (phase == OB_SDCARD_UPLOAD_PHASE_READY_TO_MERGE && (total_parts == 0 || uploaded_bytes != total_bytes || succeeded_parts != total_parts))) {
            THROW_INVALID_DATA_EXCEPTION("Inconsistent SD-card upload progress");
        }
        task_error = parseStatus(response["taskError"]);
        if(!includeParts) {
            return;
        }
        const auto &token = response["nextPageToken"];
        if(!token.isNull() && !token.isString()) {
            THROW_INVALID_DATA_EXCEPTION("Invalid SD-card upload page token");
        }
        if(token.isString() && !token.asString().empty()) {
            next_page_token = store(token.asString());
        }
        const auto &values = response["parts"];
        if(!values.isArray()) {
            THROW_INVALID_DATA_EXCEPTION("Invalid SD-card upload part list");
        }
        partResults.reserve(values.size());
        for(const auto &value: values) {
            if(!value.isObject() || !value["partNumber"].isUInt() || value["partNumber"].asUInt() == 0 || value["partNumber"].asUInt() > total_parts
               || !value["state"].isString() || (!value["sentBytes"].isNull() && !value["sentBytes"].isUInt64())
               || (!value["httpStatus"].isNull() && !value["httpStatus"].isUInt()) || (!value["etag"].isNull() && !value["etag"].isString())) {
                THROW_INVALID_DATA_EXCEPTION("Invalid SD-card upload part result");
            }
            ob_sdcard_upload_part_result part{};
            part.part_number = value["partNumber"].asUInt();
            part.state       = parsePartState(value["state"].asString());
            part.sent_bytes  = value["sentBytes"].asUInt64();
            part.http_status = value["httpStatus"].asUInt();
            auto etag        = value["etag"].asString();
            if(part.state == OB_SDCARD_UPLOAD_PART_SUCCEEDED && etag.empty()) {
                THROW_INVALID_DATA_EXCEPTION("Missing ETag for successful SD-card upload part");
            }
            part.etag  = etag.empty() ? nullptr : store(std::move(etag));
            part.error = parseStatus(value["error"]);
            partResults.push_back(part);
        }
        parts      = partResults.empty() ? nullptr : partResults.data();
        part_count = static_cast<uint32_t>(partResults.size());
    }

    std::deque<std::string>                   strings;
    std::vector<ob_sdcard_upload_part_result> partResults;
};

Json::Value parseResponse(const std::string &response) {
    Json::CharReaderBuilder reader;
    reader["collectComments"] = false;
    reader["failIfExtra"]     = true;
    const std::unique_ptr<Json::CharReader> parser(reader.newCharReader());
    Json::Value                             root;
    std::string                             errors;
    if(!parser->parse(response.data(), response.data() + response.size(), &root, &errors) || !root.isObject() || !root["code"].isInt()) {
        THROW_INVALID_DATA_EXCEPTION("Invalid SD-card multipart device response");
    }
    return root;
}

size_t receiveResponse(char *data, size_t size, size_t count, void *context) noexcept {
    auto &response = *static_cast<std::string *>(context);
    if(size != 0 && count > (kHttpResponseBytes - response.size()) / size) {
        return 0;
    }
    const size_t bytes = size * count;
    try {
        response.append(data, bytes);
        return bytes;
    }
    catch(...) {
        return 0;
    }
}

}  // namespace

SdcardMultipartUploadPort::SdcardMultipartUploadPort(IDevice *owner, std::string deviceIp)
    : owner_(owner), baseUrl_("http://" + std::move(deviceIp) + ":8080") {}

SdcardMultipartUploadPort::SdcardMultipartUploadPort(IDevice *owner, std::shared_ptr<VendorPropertyAccessor> accessor)
    : owner_(owner), accessor_(std::move(accessor)) {}

IDevice *SdcardMultipartUploadPort::getOwner() const {
    return owner_;
}

const ob_sdcard_upload_result *SdcardMultipartUploadPort::submitUpload(const char *uploadOrderId, const char *path, uint64_t fileSize,
                                                                       const ob_sdcard_upload_signed_part *parts, uint32_t partCount) const {
    auto baseRequest = orderRequest(uploadOrderId);
    requireText(path, "Missing SD-card upload file path");
    if(fileSize == 0 || !parts || partCount == 0 || partCount > fileSize) {
        THROW_INVALID_PARAM_EXCEPTION("Missing or invalid SD-card upload plan");
    }

    // Use part order and the USB envelope for both connections so a replay
    // over either transport produces the same logical batches.
    std::vector<const ob_sdcard_upload_signed_part *> orderedParts(partCount, nullptr);
    for(uint32_t i = 0; i < partCount; ++i) {
        const auto number = parts[i].range.part_number;
        if(number == 0 || number > partCount || orderedParts[number - 1]) {
            THROW_INVALID_PARAM_EXCEPTION("Invalid or duplicate SD-card upload part number");
        }
        orderedParts[number - 1] = &parts[i];
    }

    baseRequest["path"]       = path;
    baseRequest["fileSize"]   = Json::UInt64(fileSize);
    baseRequest["totalParts"] = Json::UInt(partCount);
    baseRequest["op"]         = kUsbSubmitOp;
    const auto newBatch       = [&baseRequest](uint32_t number) {
        auto batch           = baseRequest;
        batch["batchNumber"] = Json::UInt(number);
        batch["parts"]       = Json::Value(Json::arrayValue);
        return batch;
    };

    std::vector<Json::Value> batches;
    auto                     batch      = newBatch(1);
    uint64_t                 nextOffset = 0;
    for(uint32_t i = 0; i < partCount; ++i) {
        const auto &part = *orderedParts[i];
        if(part.range.offset != nextOffset || part.range.length > maxPartSize) {
            THROW_INVALID_PARAM_EXCEPTION("SD-card upload part ranges must be contiguous and at most 64 MiB each");
        }
        auto &batchParts = batch["parts"];
        batchParts.append(encodePart(part, fileSize, partCount));
        nextOffset += part.range.length;

        const bool isLast = i + 1 == partCount;
        batch["isLast"]   = isLast;
        // The byte limit is even, so padding an odd size within the limit still fits.
        if(writeRequestJson(batch).size() <= kUsbMessageBytes) {
            continue;
        }
        if(batchParts.size() > 1) {
            const auto lastIndex    = batchParts.size() - 1;
            auto       overflowPart = std::move(batchParts[lastIndex]);
            batchParts.resize(lastIndex);
            batch["isLast"] = false;
            batches.push_back(std::move(batch));

            batch = newBatch(static_cast<uint32_t>(batches.size()) + 1);
            batch["parts"].append(std::move(overflowPart));
            batch["isLast"] = isLast;
            if(writeRequestJson(batch).size() <= kUsbMessageBytes) {
                continue;
            }
        }
        THROW_INVALID_PARAM_EXCEPTION("SD-card upload part " + std::to_string(part.range.part_number) + " exceeds the 32,000-byte message limit");
    }
    if(nextOffset != fileSize) {
        THROW_INVALID_PARAM_EXCEPTION("SD-card upload plan does not cover the entire file");
    }
    batches.push_back(std::move(batch));

    std::unique_ptr<const ob_sdcard_upload_result, decltype(&freeResult)> result(nullptr, &freeResult);
    for(auto &request: batches) {
        result.reset(exchange(Operation::Submit, std::move(request)));
        if(result->status.code != 0) {
            break;
        }
    }
    return result.release();
}

const ob_sdcard_upload_result *SdcardMultipartUploadPort::queryUpload(const char *uploadOrderId, const ob_sdcard_upload_query_options *options) const {
    auto request            = orderRequest(uploadOrderId);
    request["includeParts"] = options && options->include_parts;
    if(options && options->page_token && *options->page_token) {
        if(!options->include_parts) {
            THROW_INVALID_PARAM_EXCEPTION("A page token requires requesting upload part details");
        }
        request["pageToken"] = options->page_token;
    }
    return exchange(Operation::Query, std::move(request));
}

const ob_sdcard_upload_result *SdcardMultipartUploadPort::cancelUpload(const char *uploadOrderId) const {
    return exchange(Operation::Cancel, orderRequest(uploadOrderId));
}

void SdcardMultipartUploadPort::freeResult(const ob_sdcard_upload_result *result) {
    delete static_cast<const UploadResult *>(result);
}

const ob_sdcard_upload_result *SdcardMultipartUploadPort::exchange(Operation operation, Json::Value request) const {
    const char *httpSuffix = nullptr;
    const char *usbOp      = nullptr;
    switch(operation) {
    case Operation::Submit:
        httpSuffix = "background/submit";
        usbOp      = kUsbSubmitOp;
        break;
    case Operation::Query:
        httpSuffix = "background/query";
        usbOp      = "queryUpload";
        break;
    case Operation::Cancel:
        httpSuffix = "background/cancel";
        usbOp      = "cancelUpload";
        break;
    default:
        THROW_INVALID_PARAM_EXCEPTION("Invalid SD-card multipart upload operation");
    }
    if(accessor_) {
        request["op"] = usbOp;
    }
    else {
        request.removeMember("op");
    }
    auto       payload  = writeRequestJson(request);
    const auto response = parseResponse(accessor_ ? exchangeUsb(std::move(payload)) : exchangeHttp(std::string(kHttpPathPrefix) + httpSuffix, payload));

    std::unique_ptr<UploadResult> result(new UploadResult);
    result->status = result->parseStatus(response);
    if(result->status.code != 0) {
        return result.release();
    }
    if(operation == Operation::Submit) {
        if(!response["state"].isString()) {
            THROW_INVALID_DATA_EXCEPTION("Missing SD-card upload batch state in device response");
        }
        const auto state = response["state"].asString();
        if(state == "accepted") {
            result->submit_state = OB_SDCARD_UPLOAD_SUBMIT_ACCEPTED;
        }
        else if(state == "staged" && !request["isLast"].asBool()) {
            result->submit_state = OB_SDCARD_UPLOAD_SUBMIT_STAGED;
        }
        else {
            THROW_INVALID_DATA_EXCEPTION("Invalid SD-card upload batch response");
        }
        return result.release();
    }
    if(!response["phase"].isString()) {
        THROW_INVALID_DATA_EXCEPTION("Missing SD-card upload phase in device response");
    }
    result->phase = parsePhase(response["phase"].asString());
    if(operation == Operation::Query) {
        result->parseQuery(response, request["includeParts"].asBool());
    }
    return result.release();
}

SdcardFileInfo SdcardMultipartUploadPort::getFileInfo(const std::string &path) const {
    if(accessor_) {
        return UsbFileServiceManager::queryFileInfo(*accessor_, path);
    }
    auto manager = owner_->getComponentT<ISdcardFileServiceManager>(OB_DEV_COMPONENT_SDCARD_FILE_SERVICE_MANAGER);
    return manager->getFileInfo(path);
}

std::string SdcardMultipartUploadPort::exchangeUsb(std::string request) const {
    if(request.size() % 2 != 0) {
        request.push_back(' ');
    }
    if(request.size() > kUsbMessageBytes) {
        THROW_INVALID_PARAM_EXCEPTION("SD-card multipart request exceeds the USB buffer limit");
    }
    const std::vector<uint8_t> bytes(request.begin(), request.end());
    auto                       response = accessor_->exchangeRawData(OB_RAW_DATA_SDCARD_FILE_MULTIPART_UPLOAD, bytes, kUsbMessageBytes);
    // Some Raw Data responses contain a transport alignment byte.
    if(!response.empty() && response.size() % 2 == 0 && response.back() == 0) {
        response.pop_back();
    }
    return { response.begin(), response.end() };
}

std::string SdcardMultipartUploadPort::exchangeHttp(const std::string &path, const std::string &request) const {
    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), &curl_easy_cleanup);
    if(!curl) {
        THROW_IO_EXCEPTION("Unable to initialize SD-card multipart HTTP request");
    }
    const std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(curl_slist_append(nullptr, "Content-Type: application/json"),
                                                                              &curl_slist_free_all);
    if(!headers) {
        THROW_MEMORY_EXCEPTION("Unable to allocate SD-card multipart HTTP headers");
    }
    const auto  url = baseUrl_ + path;
    std::string response;
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(curl.get(), CURLOPT_POST, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, request.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.size()));
    curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT_MS, kCommandTimeoutMs);
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT_MS, kCommandTimeoutMs);
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, receiveResponse);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &response);

    const auto result = curl_easy_perform(curl.get());
    if(result != CURLE_OK) {
        THROW_IO_EXCEPTION(std::string("SD-card multipart HTTP request failed: ") + curl_easy_strerror(result));
    }
    long status = 0;
    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);
    if(status == 409 || status == 503) {
        THROW_RESOURCE_BUSY_EXCEPTION("SD-card multipart HTTP service is busy (" + std::to_string(status) + ")");
    }
    if(status != 200) {
        THROW_IO_EXCEPTION("SD-card multipart HTTP request returned " + std::to_string(status));
    }
    return response;
}

}  // namespace libobsensor
