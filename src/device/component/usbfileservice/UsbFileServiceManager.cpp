// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "UsbFileServiceManager.hpp"
#include "UsbSdcardFileServiceProtocol.hpp"
#include "component/httpfileservice/SdcardUploadTaskListParser.hpp"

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

UsbFileServiceManager::UsbFileServiceManager(IDevice *owner, std::shared_ptr<VendorPropertyAccessor> accessor, bool firmwareQueueSupported)
    : UsbFileServiceManager(owner, std::move(accessor), firmwareQueueSupported, firmwareQueueSupported) {}

UsbFileServiceManager::UsbFileServiceManager(IDevice *owner, std::shared_ptr<VendorPropertyAccessor> accessor, bool firmwareQueueSupported,
                                             bool firmwareTaskListSupported)
    : firmwareQueueSupported_(firmwareQueueSupported), firmwareTaskListSupported_(firmwareTaskListSupported), owner_(owner), accessor_(std::move(accessor)) {
    if(!accessor_) THROW_INVALID_PARAM_EXCEPTION("USB file service requires a VendorPropertyAccessor");
    LOG_INFO("UsbFileServiceManager: upload policy={}", firmwareQueueSupported_ ? "firmware queue" : "legacy SDK queue (2 slots)");
    if(firmwareQueueSupported_) {
        uploadState_ = std::make_shared<QueuedUploadState>();
        uploadState_->accessor = accessor_;
        const auto state = uploadState_;
        uploadWorker_ = std::thread([state]() { runQueuedUploads(state); });
    }
}

UsbFileServiceManager::~UsbFileServiceManager() noexcept {
    stopUploadTaskListCallback(nullptr);
    if(uploadState_) {
        uploadState_->stop.store(true);
        uploadState_->cv.notify_all();
    }
    if(uploadWorker_.joinable()) {
        if(uploadWorker_.get_id() == std::this_thread::get_id()) {
            // Only the static upload worker remains; its captured state stays
            // alive until the loop observes stop and returns. No Manager access.
            uploadWorker_.detach();
        } else {
            uploadWorker_.join();
        }
    }
}

SdcardUploadTaskListResult UsbFileServiceManager::queryUploadTasks() const {
    const auto data = accessor_->getRawDataBounded(OB_RAW_DATA_SDCARD_FILE_UPLOAD_TASK_LIST, 1024U * 1024U, taskListStop_);
    auto result = parseSdcardUploadTaskList(std::string(data.begin(), data.end()));
    // USB task IDs are canonical, nonzero uint64 decimal strings, matching START.
    for(const auto &task : result.tasks) {
        uint64_t id = 0;
        if(task.taskId.empty() || task.taskId.front() == '0') THROW_INVALID_DATA_EXCEPTION("USB task id is not canonical decimal");
        for(char c : task.taskId) {
            if(c < '0' || c > '9' || id > ((std::numeric_limits<uint64_t>::max)() - static_cast<unsigned>(c - '0')) / 10)
                THROW_INVALID_DATA_EXCEPTION("USB task id is outside uint64 range");
            id = id * 10 + static_cast<unsigned>(c - '0');
        }
    }
    return result;
}

void UsbFileServiceManager::stopUploadTaskListThread() {
    {
        std::lock_guard<std::mutex> lock(taskListMutex_);
        taskListStop_.store(true);
        taskListCv_.notify_all();
    }
    if(taskListThread_.joinable()) taskListThread_.join();
    std::lock_guard<std::mutex> lock(taskListMutex_);
    taskListThreadId_ = std::thread::id();
    taskListRunning_ = false;
    taskListOwner_ = nullptr;
}

void UsbFileServiceManager::stopUploadTaskListCallback(const void *owner) {
    {
        std::lock_guard<std::mutex> lock(taskListMutex_);
        if(taskListRunning_ && taskListThreadId_ == std::this_thread::get_id()) {
            if(!owner || owner == taskListOwner_) {
                taskListStop_.store(true);
                taskListCv_.notify_all();
            }
            return;  // Self-stop never joins or waits for the control mutex.
        }
    }
    std::lock_guard<std::mutex> control(taskListControlMutex_);
    {
        std::lock_guard<std::mutex> lock(taskListMutex_);
        if(owner && owner != taskListOwner_) return;
    }
    stopUploadTaskListThread();
}

void UsbFileServiceManager::setUploadTaskListCallback(SdcardUploadTaskListCallback cb, uint32_t intervalMs, const void *owner) {
    if(!cb) {
        stopUploadTaskListCallback(nullptr);
        return;
    }
    if(intervalMs == 0) THROW_INVALID_PARAM_EXCEPTION("Upload-task list interval must be positive");
    if(!firmwareTaskListSupported_) THROW_UNSUPPORTED_OPERATION_EXCEPTION("USB firmware task-list enumeration is not supported by this device");
    {
        std::lock_guard<std::mutex> lock(taskListMutex_);
        if(taskListRunning_ && taskListThreadId_ == std::this_thread::get_id()) {
            THROW_WRONG_API_CALL_SEQUENCE_EXCEPTION("Cannot replace the upload-task list callback from inside its callback");
        }
    }
    std::lock_guard<std::mutex> control(taskListControlMutex_);
    stopUploadTaskListThread();
    std::lock_guard<std::mutex> lock(taskListMutex_);
    taskListStop_.store(false);
    taskListRunning_ = true;
    taskListOwner_ = owner;
    try {
        taskListThread_ = std::thread([this, cb, intervalMs]() { runUploadTaskListMonitor(cb, intervalMs); });
        taskListThreadId_ = taskListThread_.get_id();
    }
    catch(...) {
        taskListStop_.store(true);
        taskListRunning_ = false;
        taskListOwner_ = nullptr;
        throw;
    }
}

void UsbFileServiceManager::runUploadTaskListMonitor(const SdcardUploadTaskListCallback &cb, uint32_t intervalMs) noexcept {
    // Synchronize with initial publication of the thread id and owner.
    { std::lock_guard<std::mutex> lock(taskListMutex_); }
    while(!taskListStop_.load()) {
        try {
            SdcardUploadTaskListResult result;
            try {
                result = queryUploadTasks();
            }
            catch(const libobsensor_exception &e) {
                result.querySuccess = false;
                result.queryErrorCode = static_cast<int32_t>(e.getStatus());
                result.queryErrorMessage = e.what();
            }
            catch(const std::exception &e) {
                result.querySuccess = false;
                result.queryErrorCode = OB_ERROR_IO_FAILURE;
                result.queryErrorMessage = e.what();
            }
            if(!taskListStop_.load()) {
                // Callback exceptions are isolated from the query and never
                // generate a second callback for the same polling cycle.
                try { cb(result); }
                catch(...) { LOG_ERROR("UsbFileServiceManager: upload-task list callback threw an exception"); }
            }
        }
        catch(...) {
            LOG_ERROR("UsbFileServiceManager: unexpected upload-task monitor error");
        }
        std::unique_lock<std::mutex> lock(taskListMutex_);
        taskListCv_.wait_for(lock, std::chrono::milliseconds(intervalMs), [this]() { return taskListStop_.load(); });
    }
    std::lock_guard<std::mutex> lock(taskListMutex_);
    taskListRunning_ = false;
}

IDevice *UsbFileServiceManager::getOwner() const { return owner_; }

std::vector<uint8_t> UsbFileServiceManager::makePathRequest(const std::string &path) {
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
    return queryFileInfo(*accessor_, path);
}

SdcardFileInfo UsbFileServiceManager::queryFileInfo(VendorPropertyAccessor &accessor, const std::string &path) {
    const auto response = accessor.exchangeStructureData(OB_STRUCT_SDCARD_FILE_STAT, makePathRequest(path));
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

uint64_t UsbFileServiceManager::startQueuedUpload(const std::shared_ptr<QueuedUploadState> &state,
                                                const std::string &path, const std::string &url) {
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
    const auto response = state->accessor->exchangeRawData(OB_RAW_DATA_SDCARD_FILE_UPLOAD_START, request, 16 * 1024);
    if(response.size() != sizeof(SdcardFileUploadStartResponse)) THROW_IO_EXCEPTION("USB upload start response size is invalid");
    SdcardFileUploadStartResponse start{};
    std::memcpy(&start, response.data(), sizeof(start));
    if(start.taskId == 0 || !std::all_of(std::begin(start.reserved), std::end(start.reserved), [](uint8_t value) { return value == 0; })) {
        THROW_IO_EXCEPTION("USB upload start response is invalid");
    }
    LOG_DEBUG("UsbFileServiceManager: upload started, file={}, taskId={}", path, start.taskId);
    return start.taskId;
}

void UsbFileServiceManager::emitQueuedUpload(const std::shared_ptr<UploadOperation> &operation, SdcardDownloadProgressCallback &cb,
                                 ob_sdcard_download_state state, const std::string &name, int percent,
                                 const std::string &md5, bool terminal) {
    if(terminal && operation->terminal.exchange(true)) return;
    if(cb) {
        try { cb(state, name, percent, md5); }
        catch(...) { LOG_ERROR("UsbFileServiceManager: upload progress callback threw an exception"); }
    }
}

bool UsbFileServiceManager::pollQueuedUpload(const std::shared_ptr<QueuedUploadState> &worker, const std::shared_ptr<QueuedUpload> &job) {
    SdcardFileUploadStatusRequest request{};
    request.taskId = job->operation->taskId;
    const auto response = worker->accessor->exchangeStructureData(OB_STRUCT_SDCARD_FILE_UPLOAD_STATUS,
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
              job->operation->taskId, static_cast<unsigned int>(status.taskState), status.percent,
              status.sentBytes, status.totalBytes, static_cast<unsigned int>(status.uploadErrorCode), statusMessage);
    if(state == UsbUploadTaskState::Pending || state == UsbUploadTaskState::Uploading) {
        emitQueuedUpload(job->operation, job->callback, OB_SDCARD_DOWNLOAD_TRANSFERRING, baseName(job->path), static_cast<int>(status.percent), "");
    } else if(state == UsbUploadTaskState::Done) {
        emitQueuedUpload(job->operation, job->callback, OB_SDCARD_DOWNLOAD_DONE, baseName(job->path), 100, std::string(status.md5Base64, 24), true); return true;
    } else if(state == UsbUploadTaskState::Cancelled) {
        emitQueuedUpload(job->operation, job->callback, OB_SDCARD_DOWNLOAD_CANCELLED, baseName(job->path), -1, "", true); return true;
    } else if(state == UsbUploadTaskState::Failed) {
        emitQueuedUpload(job->operation, job->callback, stateFromError(status.uploadErrorCode), baseName(job->path), -1, "", true); return true;
    } else THROW_IO_EXCEPTION("USB upload status returned unknown state");
    return false;
}

void UsbFileServiceManager::runQueuedUploads(const std::shared_ptr<QueuedUploadState> &state) noexcept {
    try {
        while(!state->stop.load()) {
            std::vector<std::shared_ptr<QueuedUpload>> jobs;
            uint64_t generation;
            {
                std::unique_lock<std::mutex> lock(state->operationsMutex);
                if(state->jobs.empty()) state->cv.wait(lock, [state]() { return state->stop.load() || !state->jobs.empty(); });
                if(state->stop.load()) break;
                jobs = state->jobs;
                generation = state->submissionGeneration;
            }
            // Submit the entire current batch before polling. Firmware owns scheduling.
            for(const auto &job : jobs) {
                if(state->stop.load()) break;
                try {
                    bool done = false;
                    if(job->operation->taskId == 0) {
                        {
                            std::lock_guard<std::mutex> command(state->commandMutex);
                            if(state->stop.load()) break;
                            if(job->operation->cancelled.load()) {
                                done = true;
                            } else {
                                job->operation->taskId = startQueuedUpload(state, job->path, job->url);
                                job->url.clear();
                            }
                        }
                        if(done) emitQueuedUpload(job->operation, job->callback, OB_SDCARD_DOWNLOAD_CANCELLED, baseName(job->path), -1, "", true);
                    }
                }
                catch(...) {
                    emitQueuedUpload(job->operation, job->callback,
                         job->operation->cancelled.load() ? OB_SDCARD_DOWNLOAD_CANCELLED : OB_SDCARD_DOWNLOAD_FAILED,
                         baseName(job->path), -1, "", true);
                    LOG_WARN("USB upload tracking failed, file={}, taskId={}; firmware task may still exist", job->path, job->operation->taskId);
                }
            }
            for(const auto &job : jobs) {
                if(state->stop.load()) break;
                {
                    std::lock_guard<std::mutex> lock(state->operationsMutex);
                    if(state->submissionGeneration != generation) break;
                    // New submissions take priority without scanning all jobs per poll.
                }
                if(job->operation->terminal.load()) continue;
                try {
                    pollQueuedUpload(state, job);
                }
                catch(...) {
                    // A host query failure never cancels an already accepted firmware task.
                    emitQueuedUpload(job->operation, job->callback,
                         job->operation->cancelled.load() ? OB_SDCARD_DOWNLOAD_CANCELLED : OB_SDCARD_DOWNLOAD_FAILED,
                         baseName(job->path), -1, "", true);
                    LOG_WARN("USB upload tracking failed, file={}, taskId={}; firmware task may still exist", job->path, job->operation->taskId);
                }
            }
            {
                std::unique_lock<std::mutex> lock(state->operationsMutex);
                state->jobs.erase(std::remove_if(state->jobs.begin(), state->jobs.end(), [](const std::shared_ptr<QueuedUpload> &job) {
                    return job->operation->terminal.load();
                }), state->jobs.end());
                state->operations.erase(std::remove_if(state->operations.begin(), state->operations.end(), [](const std::shared_ptr<UploadOperation> &op) {
                    return op->terminal.load();
                }), state->operations.end());
                state->cv.wait_for(lock, std::chrono::milliseconds(500), [state, generation]() {
                    return state->stop.load() || state->submissionGeneration != generation;
                });
            }
        }
    }
    catch(...) {
        state->stop.store(true);
        std::vector<std::shared_ptr<QueuedUpload>> pending;
        {
            std::lock_guard<std::mutex> lock(state->operationsMutex);
            pending.swap(state->jobs);
        }
        for(const auto &job : pending) {
            if(job->operation->terminal.load()) continue;
            emitQueuedUpload(job->operation, job->callback, OB_SDCARD_DOWNLOAD_FAILED, job->path, -1, "", true);
        }
    }
    // Discard only local tracking. Accepted firmware tasks continue.
    std::lock_guard<std::mutex> lock(state->operationsMutex);
    state->operations.erase(std::remove_if(state->operations.begin(), state->operations.end(), [](const std::shared_ptr<UploadOperation> &op) {
        return op->terminal.load();
    }), state->operations.end());
    // On normal teardown the remaining operation records die with the manager.
    // Keep unrelated synchronous operations registered if the worker failed.
    state->jobs.clear();
}

void UsbFileServiceManager::downloadToUrl(const std::string &path, const std::string &url, SdcardDownloadProgressCallback cb, bool async) {
    if(firmwareQueueSupported_) {
        const auto state = uploadState_;
        auto job = std::make_shared<QueuedUpload>();
        job->path = path;
        job->url = url;
        job->callback = std::move(cb);
        job->operation = std::make_shared<UploadOperation>();
        {
            std::lock_guard<std::mutex> lock(state->operationsMutex);
            if(state->stop.load()) THROW_IO_EXCEPTION("USB upload worker is stopped");
            state->operations.push_back(job->operation);
            if(async) {
                try { state->jobs.push_back(job); }
                catch(...) { state->operations.pop_back(); throw; }
                ++state->submissionGeneration;
            }
        }
        if(async) {
            state->cv.notify_all();
            return;
        }
        // Synchronous uploads keep polling AND callbacks on the calling thread,
        // as before. Only the legacy two-slot gate is bypassed.
        const auto unregister = [state, &job]() {
            std::lock_guard<std::mutex> lock(state->operationsMutex);
            state->operations.erase(std::remove(state->operations.begin(), state->operations.end(), job->operation), state->operations.end());
        };
        try {
            bool cancelled;
            {
                std::lock_guard<std::mutex> command(state->commandMutex);
                cancelled = job->operation->cancelled.load();
                if(!cancelled) job->operation->taskId = startQueuedUpload(state, path, url);
            }
            if(cancelled) {
                emitQueuedUpload(job->operation, job->callback, OB_SDCARD_DOWNLOAD_CANCELLED, baseName(path), -1, "", true);
            } else {
                while(!pollQueuedUpload(state, job)) std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        }
        catch(...) {
            emitQueuedUpload(job->operation, job->callback, job->operation->cancelled.load() ? OB_SDCARD_DOWNLOAD_CANCELLED : OB_SDCARD_DOWNLOAD_FAILED,
                 baseName(path), -1, "", true);
            unregister();
            if(!job->operation->cancelled.load()) throw;
            return;
        }
        unregister();
        return;
    }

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
        if(firmwareQueueSupported_) {
            const auto state = uploadState_;
            {
                std::lock_guard<std::mutex> lock(state->operationsMutex);
                for(const auto &op : state->operations) op->cancelled = true;
            }
            state->cv.notify_all();
            std::lock_guard<std::mutex> command(state->commandMutex);
            OBPropertyValue value{}; value.intValue = 1;
            state->accessor->setPropertyValue(OB_PROP_SDCARD_FILE_UPLOAD_CANCEL_BOOL, value);
            LOG_DEBUG("UsbFileServiceManager: cancel requested");
            return;
        }
        { std::lock_guard<std::mutex> lock(operationsMutex_); for(const auto &op : operations_) op->cancelled = true; }
        uploadSlotCv_.notify_all();
        std::lock_guard<std::mutex> lock(deviceUploadCommandMutex_);
        OBPropertyValue value{}; value.intValue = 1;
        accessor_->setPropertyValue(OB_PROP_SDCARD_FILE_UPLOAD_CANCEL_BOOL, value);
        LOG_DEBUG("UsbFileServiceManager: cancel requested");
    } catch(...) {}
}

}  // namespace libobsensor
