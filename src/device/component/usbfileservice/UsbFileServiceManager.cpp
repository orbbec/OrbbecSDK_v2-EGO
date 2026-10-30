// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "UsbFileServiceManager.hpp"
#include "UsbSdcardFileServiceProtocol.hpp"

#include "exception/ObException.hpp"
#include "logger/Logger.hpp"
#include "property/InternalProperty.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <exception>
#include <iterator>
#include <limits>
#include <thread>
#include <utility>

namespace libobsensor {
namespace {
using namespace usbSdcardFileService;

std::string baseName(const std::string &path) {
    const auto pos = path.find_last_of('/');
    return pos == std::string::npos ? path : path.substr(pos + 1);
}

std::string redactUrlForLog(const std::string &url) {
    const auto queryPos = url.find('?');
    return queryPos == std::string::npos ? url : url.substr(0, queryPos) + "?<redacted>";
}

std::string sanitizeForLog(const uint8_t *data, size_t size, size_t maxLength = 256) {
    std::string result;
    result.reserve((std::min)(size, maxLength));
    for(size_t i = 0; i < size && result.size() < maxLength; ++i) {
        const auto value = data[i];
        result.push_back(value >= 0x20 && value <= 0x7e ? static_cast<char>(value) : '?');
    }
    if(size > maxLength) {
        result += "...";
    }
    return result;
}

ob_sdcard_download_state stateFromError(uint8_t error) {
    switch(static_cast<UsbUploadTaskErrorCode>(error)) {
    case UsbUploadTaskErrorCode::ConnectFailed:
    case UsbUploadTaskErrorCode::NetworkError: return OB_SDCARD_DOWNLOAD_FAILED_NETWORK;
    case UsbUploadTaskErrorCode::RemoteRejected: return OB_SDCARD_DOWNLOAD_FAILED_SERVER;
    case UsbUploadTaskErrorCode::Timeout: return OB_SDCARD_DOWNLOAD_FAILED_TIMEOUT;
    case UsbUploadTaskErrorCode::Cancelled: return OB_SDCARD_DOWNLOAD_CANCELLED;
    default: return OB_SDCARD_DOWNLOAD_FAILED;
    }
}

bool isBase64Md5(const char (&value)[24]) {
    if(value[22] != '=' || value[23] != '=') return false;
    return std::all_of(value, value + 22, [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/';
    });
}
}  // namespace

UsbFileServiceManager::UsbFileServiceManager(IDevice *owner, std::shared_ptr<VendorPropertyAccessor> accessor)
    : owner_(owner), accessor_(std::move(accessor)) {
    if(!accessor_) THROW_INVALID_PARAM_EXCEPTION("USB file service requires a VendorPropertyAccessor");
}

IDevice *UsbFileServiceManager::getOwner() const { return owner_; }

std::vector<uint8_t> UsbFileServiceManager::makePathRequest(const std::string &path) const {
    if(path.empty() || path.size() > static_cast<size_t>((std::numeric_limits<uint16_t>::max)())) {
        THROW_INVALID_PARAM_EXCEPTION("Invalid SD-card path length");
    }
    SdcardFilePathRequestHeader header{ static_cast<uint16_t>(path.size()) };
    const size_t size = sizeof(header) + path.size() + 14;
    std::vector<uint8_t> request((size + 1) & ~size_t(1), 0);
    std::memcpy(request.data(), &header, sizeof(header));
    std::memcpy(request.data() + sizeof(header), path.data(), path.size());
    return request;
}

SdcardFileInfo UsbFileServiceManager::getFileInfo(const std::string &path) const {
    const auto response = accessor_->exchangeStructureData(OB_STRUCT_SDCARD_FILE_STAT, makePathRequest(path));
    if(response.size() != sizeof(SdcardFileStatResponse)) THROW_IO_EXCEPTION("USB file stat response size is invalid");
    SdcardFileStatResponse stat{};
    std::memcpy(&stat, response.data(), sizeof(stat));
    if(stat.exists > 1 || stat.isDirectory > 1 || stat.hasDuration > 1
       || !std::all_of(std::begin(stat.reserved), std::end(stat.reserved), [](uint8_t value) { return value == 0; })
       || ((!stat.exists || stat.isDirectory) && (stat.hasDuration || stat.durationMs != 0))) {
        THROW_IO_EXCEPTION("USB file stat response is invalid");
    }
    SdcardFileInfo info;
    info.exists = stat.exists != 0;
    info.isDir = stat.isDirectory != 0;
    info.size = stat.sizeBytes;
    info.hasDuration = info.exists && !info.isDir && stat.hasDuration != 0;
    info.durationMs = info.hasDuration ? stat.durationMs : 0;
    return info;
}

std::vector<SdcardFileEntry> UsbFileServiceManager::listFiles(const std::string &path, bool recursive) const {
    if(path.size() > static_cast<size_t>((std::numeric_limits<uint16_t>::max)())) THROW_INVALID_PARAM_EXCEPTION("SD-card path is too long");
    SdcardFileListRequestHeader header{ static_cast<uint16_t>(path.size()), static_cast<uint8_t>(recursive ? 1 : 0) };
    const size_t size = sizeof(header) + path.size() + 13;
    std::vector<uint8_t> request((size + 1) & ~size_t(1), 0);
    std::memcpy(request.data(), &header, sizeof(header));
    if(!path.empty()) std::memcpy(request.data() + sizeof(header), path.data(), path.size());
    const auto response = accessor_->exchangeRawData(OB_RAW_DATA_SDCARD_FILE_LIST, request, 16U * 1024U * 1024U);
    if(response.size() < sizeof(SdcardFileListResponseHeader)) THROW_IO_EXCEPTION("USB file list response is too short");
    SdcardFileListResponseHeader responseHeader{};
    std::memcpy(&responseHeader, response.data(), sizeof(responseHeader));
    if(responseHeader.entryCount > 5000
       || !std::all_of(std::begin(responseHeader.reserved), std::end(responseHeader.reserved), [](uint8_t value) { return value == 0; })) {
        THROW_IO_EXCEPTION("USB file list response is invalid");
    }
    size_t offset = sizeof(responseHeader);
    std::vector<SdcardFileEntry> entries;
    entries.reserve(responseHeader.entryCount);
    for(uint32_t i = 0; i < responseHeader.entryCount; ++i) {
        if(offset + sizeof(SdcardFileListEntryHeader) > response.size()) THROW_IO_EXCEPTION("USB file list entry is truncated");
        SdcardFileListEntryHeader entryHeader{};
        std::memcpy(&entryHeader, response.data() + offset, sizeof(entryHeader));
        offset += sizeof(entryHeader);
        if(entryHeader.nameLength == 0 || entryHeader.isDirectory > 1 || offset + entryHeader.nameLength + 5 > response.size()) {
            THROW_IO_EXCEPTION("USB file list entry is invalid");
        }
        SdcardFileEntry entry;
        entry.name.assign(reinterpret_cast<const char *>(response.data() + offset), entryHeader.nameLength);
        entry.isDir = entryHeader.isDirectory != 0;
        entry.size = entryHeader.sizeBytes;
        entries.emplace_back(std::move(entry));
        offset += entryHeader.nameLength;
        if(!std::all_of(response.begin() + offset, response.begin() + offset + 5, [](uint8_t value) { return value == 0; })) {
            THROW_IO_EXCEPTION("USB file list entry reserved bytes are invalid");
        }
        offset += 5;
    }
    if(offset != response.size()) {
        const auto paddingSize = response.size() - offset;
        if((offset % 2) == 0 || paddingSize != 1 || response[offset] != 0) {
            THROW_IO_EXCEPTION("USB file list response has trailing data");
        }
    }
    return entries;
}

void UsbFileServiceManager::deleteFile(const std::string &path) const {
    accessor_->setStructureData(OB_STRUCT_SDCARD_FILE_DELETE, makePathRequest(path));
}

void UsbFileServiceManager::downloadToLocal(const std::string &, const std::string &, SdcardDownloadProgressCallback, bool) {
    THROW_UNSUPPORTED_OPERATION_EXCEPTION("SD-card download to local is not supported over USB");
}

uint64_t UsbFileServiceManager::startUpload(const std::string &path, const std::string &url) const {
    if(path.empty() || url.empty() || path.size() > static_cast<size_t>((std::numeric_limits<uint16_t>::max)())
       || url.size() > static_cast<size_t>((std::numeric_limits<uint16_t>::max)())) {
        THROW_INVALID_PARAM_EXCEPTION("Upload path or URL is invalid");
    }
    LOG_DEBUG("UsbFileServiceManager: upload initiate, file={}, destination={}", path, redactUrlForLog(url));

    SdcardFileUploadStartRequestHeader header{ static_cast<uint16_t>(path.size()), static_cast<uint16_t>(url.size()) };
    const size_t size = sizeof(header) + path.size() + url.size() + 12;
    std::vector<uint8_t> request((size + 1) & ~size_t(1), 0);
    std::memcpy(request.data(), &header, sizeof(header));
    std::memcpy(request.data() + sizeof(header), path.data(), path.size());
    std::memcpy(request.data() + sizeof(header) + path.size(), url.data(), url.size());
    const auto response = accessor_->exchangeRawData(OB_RAW_DATA_SDCARD_FILE_UPLOAD_START, request, 16 * 1024);
    if(response.size() != sizeof(SdcardFileUploadStartResponse)) THROW_IO_EXCEPTION("USB upload start response size is invalid");
    SdcardFileUploadStartResponse start{};
    std::memcpy(&start, response.data(), sizeof(start));
    if(start.taskId == 0 || !std::all_of(std::begin(start.reserved), std::end(start.reserved), [](uint8_t value) { return value == 0; })) {
        THROW_IO_EXCEPTION("USB upload start response is invalid");
    }
    LOG_DEBUG("UsbFileServiceManager: upload started, file={}, taskId={}", path, start.taskId);
    return start.taskId;
}

void UsbFileServiceManager::emit(const std::shared_ptr<UploadOperation> &operation, SdcardDownloadProgressCallback &cb,
                                 ob_sdcard_download_state state, const std::string &name, int percent,
                                 const std::string &md5, bool terminal) const {
    if(terminal && operation->terminal.exchange(true)) return;
    if(cb) {
        try { cb(state, name, percent, md5); }
        catch(...) {}
    }
}

void UsbFileServiceManager::runUpload(const std::string &path, const std::string &url, SdcardDownloadProgressCallback cb,
                                      const std::shared_ptr<UploadOperation> &operation) {
    const auto name = baseName(path);
    bool uploadSlotAcquired = false;
    const auto releaseUploadSlot = [this, &uploadSlotAcquired]() {
        if(!uploadSlotAcquired) return;
        {
            std::lock_guard<std::mutex> lock(uploadSlotMutex_);
            --activeUploads_;
        }
        uploadSlotAcquired = false;
        uploadSlotCv_.notify_one();
    };
    try {
        emit(operation, cb, OB_SDCARD_DOWNLOAD_TRANSFERRING, name, 0, "");
        bool cancelledWhileWaiting = false;
        {
            std::unique_lock<std::mutex> lock(uploadSlotMutex_);
            uploadSlotCv_.wait(lock, [&operation, this]() { return operation->cancelled || activeUploads_ < kMaxConcurrentUploads; });
            if(operation->cancelled) {
                cancelledWhileWaiting = true;
            } else {
                ++activeUploads_;
                uploadSlotAcquired = true;
            }
        }
        if(cancelledWhileWaiting) {
            emit(operation, cb, OB_SDCARD_DOWNLOAD_CANCELLED, name, -1, "", true);
            return;
        }
        bool cancelledBeforeStart = false;
        {
            std::lock_guard<std::mutex> lock(deviceUploadCommandMutex_);
            if(operation->cancelled) {
                cancelledBeforeStart = true;
            } else {
                operation->taskId = startUpload(path, url);
            }
        }
        if(cancelledBeforeStart) {
            releaseUploadSlot();
            emit(operation, cb, OB_SDCARD_DOWNLOAD_CANCELLED, name, -1, "", true);
            return;
        }
        // After a task has been created, a global cancel only requests firmware
        // cancellation. Keep polling until the firmware reports its terminal state.
        while(true) {
            SdcardFileUploadStatusRequest request{};
            request.taskId = operation->taskId;
            const auto response = accessor_->exchangeStructureData(OB_STRUCT_SDCARD_FILE_UPLOAD_STATUS,
                std::vector<uint8_t>(reinterpret_cast<uint8_t *>(&request), reinterpret_cast<uint8_t *>(&request) + sizeof(request)));
            if(response.size() < sizeof(SdcardFileUploadStatusResponseHeader) + 16) THROW_IO_EXCEPTION("USB upload status response is too short");
            SdcardFileUploadStatusResponseHeader status{};
            std::memcpy(&status, response.data(), sizeof(status));
            const size_t unalignedSize = sizeof(status) + status.messageLength + 16;
            const size_t expectedSize = (unalignedSize + 1) & ~size_t(1);
            if(response.size() != expectedSize || status.percent > 100 || status.sentBytes > status.totalBytes || status.messageLength > 256
               || !std::all_of(response.begin() + sizeof(status) + status.messageLength,
                               response.begin() + sizeof(status) + status.messageLength + 16,
                               [](uint8_t value) { return value == 0; })
               || (expectedSize != unalignedSize && response.back() != 0)) {
                THROW_IO_EXCEPTION("USB upload status response is invalid");
            }
            const auto state = static_cast<UsbUploadTaskState>(status.taskState);
            const bool md5IsZero = std::all_of(std::begin(status.md5Base64), std::end(status.md5Base64), [](char value) { return value == 0; });
            if(status.taskState > static_cast<uint8_t>(UsbUploadTaskState::Cancelled)
               || status.uploadErrorCode > static_cast<uint8_t>(UsbUploadTaskErrorCode::Cancelled)
               || (state == UsbUploadTaskState::Pending && status.percent != 0)
               || (state == UsbUploadTaskState::Done && (status.percent != 100 || md5IsZero || !isBase64Md5(status.md5Base64)))
               || (state != UsbUploadTaskState::Done && !md5IsZero)
               || ((state == UsbUploadTaskState::Pending || state == UsbUploadTaskState::Uploading || state == UsbUploadTaskState::Done)
                   && status.uploadErrorCode != static_cast<uint8_t>(UsbUploadTaskErrorCode::None))
               || (state == UsbUploadTaskState::Cancelled
                   && status.uploadErrorCode != static_cast<uint8_t>(UsbUploadTaskErrorCode::Cancelled))
               || (state == UsbUploadTaskState::Failed
                   && status.uploadErrorCode == static_cast<uint8_t>(UsbUploadTaskErrorCode::None))) {
                THROW_IO_EXCEPTION("USB upload status fields are invalid");
            }
            const auto statusMessage = sanitizeForLog(response.data() + sizeof(status), status.messageLength);
            LOG_DEBUG("UsbFileServiceManager: upload status, taskId={}, state={}, percent={}, sentBytes={}, totalBytes={}, errorCode={}, message={}",
                      operation->taskId, static_cast<unsigned int>(status.taskState), status.percent,
                      status.sentBytes, status.totalBytes, static_cast<unsigned int>(status.uploadErrorCode), statusMessage);
            if(state == UsbUploadTaskState::Pending || state == UsbUploadTaskState::Uploading) {
                emit(operation, cb, OB_SDCARD_DOWNLOAD_TRANSFERRING, name, static_cast<int>(status.percent), "");
            } else if(state == UsbUploadTaskState::Done) {
                releaseUploadSlot();
                emit(operation, cb, OB_SDCARD_DOWNLOAD_DONE, name, 100, std::string(status.md5Base64, 24), true); return;
            } else if(state == UsbUploadTaskState::Cancelled) {
                releaseUploadSlot();
                emit(operation, cb, OB_SDCARD_DOWNLOAD_CANCELLED, name, -1, "", true); return;
            } else if(state == UsbUploadTaskState::Failed) {
                releaseUploadSlot();
                emit(operation, cb, stateFromError(status.uploadErrorCode), name, -1, "", true); return;
            } else THROW_IO_EXCEPTION("USB upload status returned unknown state");
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    } catch(const std::exception &e) {
        releaseUploadSlot();
        emit(operation, cb, operation->cancelled ? OB_SDCARD_DOWNLOAD_CANCELLED : OB_SDCARD_DOWNLOAD_FAILED, name, -1, "", true);
        LOG_WARN("UsbFileServiceManager: upload finished abnormally, file={}, taskId={}, cancelled={}, reason={}",
                 path, operation->taskId, operation->cancelled.load(), e.what());
        if(!operation->cancelled) throw;
    }
    catch(...) {
        releaseUploadSlot();
        emit(operation, cb, operation->cancelled ? OB_SDCARD_DOWNLOAD_CANCELLED : OB_SDCARD_DOWNLOAD_FAILED, name, -1, "", true);
        LOG_WARN("UsbFileServiceManager: upload finished abnormally, file={}, taskId={}, cancelled={}, reason=unknown exception",
                 path, operation->taskId, operation->cancelled.load());
        if(!operation->cancelled) throw;
    }
}

void UsbFileServiceManager::downloadToUrl(const std::string &path, const std::string &url, SdcardDownloadProgressCallback cb, bool async) {
    auto self = shared_from_this();
    auto operation = std::make_shared<UploadOperation>();
    { std::lock_guard<std::mutex> lock(operationsMutex_); operations_.push_back(operation); }
    auto work = [self, path, url, cb, operation, async]() mutable {
        try {
            self->runUpload(path, url, cb, operation);
        }
        catch(...) {
            std::lock_guard<std::mutex> lock(self->operationsMutex_);
            self->operations_.erase(std::remove(self->operations_.begin(), self->operations_.end(), operation), self->operations_.end());
            if(!async) throw;
            return;
        }
        std::lock_guard<std::mutex> lock(self->operationsMutex_);
        self->operations_.erase(std::remove(self->operations_.begin(), self->operations_.end(), operation), self->operations_.end());
    };
    if(async) {
        try {
            std::thread([work]() mutable { work(); }).detach();
        }
        catch(...) {
            std::lock_guard<std::mutex> lock(operationsMutex_);
            operations_.erase(std::remove(operations_.begin(), operations_.end(), operation), operations_.end());
            throw;
        }
    } else {
        work();
    }
}

void UsbFileServiceManager::cancel() noexcept {
    try {
        { std::lock_guard<std::mutex> lock(operationsMutex_); for(const auto &op : operations_) op->cancelled = true; }
        uploadSlotCv_.notify_all();
        std::lock_guard<std::mutex> lock(deviceUploadCommandMutex_);
        OBPropertyValue value{}; value.intValue = 1;
        accessor_->setPropertyValue(OB_PROP_SDCARD_FILE_UPLOAD_CANCEL_BOOL, value);
        LOG_DEBUG("UsbFileServiceManager: cancel requested");
    } catch(...) {}
}

}  // namespace libobsensor
