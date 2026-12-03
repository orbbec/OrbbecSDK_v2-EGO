// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "component/httpfileservice/ISdcardFileServiceManager.hpp"
#include "property/VendorPropertyAccessor.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>
#include <thread>

namespace libobsensor {

class UsbFileServiceManager final : public ISdcardFileServiceManager,
                                    public std::enable_shared_from_this<UsbFileServiceManager> {
public:
    UsbFileServiceManager(IDevice *owner, std::shared_ptr<VendorPropertyAccessor> accessor, bool firmwareQueueSupported = false);
    UsbFileServiceManager(IDevice *owner, std::shared_ptr<VendorPropertyAccessor> accessor, bool firmwareQueueSupported,
                          bool firmwareTaskListSupported);
    ~UsbFileServiceManager() noexcept override;
    IDevice *getOwner() const override;
    SdcardFileInfo getFileInfo(const std::string &path) const override;
    static SdcardFileInfo queryFileInfo(VendorPropertyAccessor &accessor, const std::string &path);
    std::vector<SdcardFileEntry> listFiles(const std::string &path, bool recursive) const override;
    void downloadToLocal(const std::string &, const std::string &, SdcardDownloadProgressCallback, bool) override;
    void downloadToUrl(const std::string &devicePath, const std::string &remoteUrl,
                       SdcardDownloadProgressCallback cb, bool async) override;
    void deleteFile(const std::string &path) const override;
    void cancel() noexcept override;
    void setUploadTaskListCallback(SdcardUploadTaskListCallback cb, uint32_t intervalMs, const void *owner) override;
    void stopUploadTaskListCallback(const void *owner) override;

private:
    struct UploadOperation { std::atomic_bool cancelled{ false }; std::atomic_bool terminal{ false }; uint64_t taskId = 0; };
    enum { kMaxConcurrentUploads = 2 };
    static std::vector<uint8_t> makePathRequest(const std::string &path);
    uint64_t startUpload(const std::string &path, const std::string &url) const;
    void runUpload(const std::string &path, const std::string &url, SdcardDownloadProgressCallback cb,
                   const std::shared_ptr<UploadOperation> &operation);
    void emit(const std::shared_ptr<UploadOperation> &operation, SdcardDownloadProgressCallback &cb,
              ob_sdcard_download_state state, const std::string &name, int percent, const std::string &md5, bool terminal = false) const;

    struct QueuedUpload {
        std::string path, url;
        SdcardDownloadProgressCallback callback;
        std::shared_ptr<UploadOperation> operation;
    };
    // The worker owns this state independently of the Manager. A progress
    // callback can release its device without leaving a dangling worker `this`.
    struct QueuedUploadState {
        std::shared_ptr<VendorPropertyAccessor> accessor;
        std::atomic<bool> stop{ false };
        std::mutex operationsMutex;
        std::mutex commandMutex;
        std::condition_variable cv;
        std::vector<std::shared_ptr<QueuedUpload>> jobs;
        std::vector<std::shared_ptr<UploadOperation>> operations;
        uint64_t submissionGeneration = 0; // Guarded by operationsMutex.
    };
    static void runQueuedUploads(const std::shared_ptr<QueuedUploadState> &state) noexcept;
    static uint64_t startQueuedUpload(const std::shared_ptr<QueuedUploadState> &state,
                                      const std::string &path, const std::string &url);
    static bool pollQueuedUpload(const std::shared_ptr<QueuedUploadState> &state, const std::shared_ptr<QueuedUpload> &job);
    static void emitQueuedUpload(const std::shared_ptr<UploadOperation> &operation, SdcardDownloadProgressCallback &cb,
                                 ob_sdcard_download_state state, const std::string &name, int percent,
                                 const std::string &md5, bool terminal = false);
    SdcardUploadTaskListResult queryUploadTasks() const;
    void runUploadTaskListMonitor(const SdcardUploadTaskListCallback &cb, uint32_t intervalMs) noexcept;
    void stopUploadTaskListThread();
    const bool firmwareQueueSupported_;
    const bool firmwareTaskListSupported_;
    std::shared_ptr<QueuedUploadState> uploadState_;
    std::thread uploadWorker_;
    std::mutex taskListControlMutex_;
    std::mutex taskListMutex_;
    std::condition_variable taskListCv_;
    std::thread taskListThread_;
    std::thread::id taskListThreadId_;
    bool taskListRunning_ = false;
    const void *taskListOwner_ = nullptr;
    std::atomic<bool> taskListStop_{ true };

    IDevice *owner_;
    std::shared_ptr<VendorPropertyAccessor> accessor_;
    mutable std::mutex operationsMutex_;
    mutable std::mutex deviceUploadCommandMutex_;
    mutable std::mutex uploadSlotMutex_;
    std::condition_variable uploadSlotCv_;
    uint32_t activeUploads_ = 0;
    std::vector<std::shared_ptr<UploadOperation>> operations_;
};

}  // namespace libobsensor
