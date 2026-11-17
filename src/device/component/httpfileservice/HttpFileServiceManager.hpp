// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "ISdcardFileServiceManager.hpp"
#include "IDevice.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace libobsensor {

// Each Device chooses its capability. Unconfigured devices keep the original
// SDK scheduling behavior; no model/version checks belong in this manager.
struct UploadPolicy {
    bool firmwareQueueSupported = false;
};

class HttpFileServiceManager : public ISdcardFileServiceManager,
                               public std::enable_shared_from_this<HttpFileServiceManager> {
public:
    HttpFileServiceManager(IDevice *owner, std::string deviceIp, UploadPolicy uploadPolicy = {});
    ~HttpFileServiceManager() noexcept override;

    IDevice *getOwner() const override;

    SdcardFileInfo               getFileInfo(const std::string &path) const override;
    std::vector<SdcardFileEntry> listFiles(const std::string &path, bool recursive) const override;

    /**
     * Download a single file from the SD card.
     * async=false : blocks the calling thread; errors thrown as exceptions.
     * async=true  : returns immediately; result reported via callback.
     * Multiple concurrent calls are allowed regardless of async mode.
     */
    void downloadToLocal(const std::string &devicePath, const std::string &localPath,
                         SdcardDownloadProgressCallback cb, bool async) override;

    /**
     * Push a file to a remote HTTP or HTTPS URL via the device (async firmware task).
     * TLS for HTTPS destinations is handled by the device firmware.
     * async=false : blocks the calling thread until the device reports done/failed.
     * async=true  : returns immediately; result reported via callback.
     * Legacy mode retains the original two SDK upload slots. Only a Device
     * that explicitly enables firmware queueing bypasses those slots.
     */
    void downloadToUrl(const std::string &devicePath, const std::string &remoteUrl,
                       SdcardDownloadProgressCallback cb, bool async) override;

    void deleteFile(const std::string &path) const override;

    /**
     * Cancel ALL in-progress download/upload operations.
     * Thread-safe; safe to call from any thread.
     */
    void cancel() noexcept override;

    void setUploadTaskListCallback(SdcardUploadTaskListCallback cb, uint32_t intervalMs, const void *owner) override;
    void stopUploadTaskListCallback(const void *owner) override;

private:
    // Original upload implementation from dd75bab5, kept intact for legacy
    // firmware (including its callback, cancellation and error ordering).
    void downloadToUrlLegacy(const std::string &devicePath, const std::string &remoteUrl,
                             SdcardDownloadProgressCallback cb, bool async);
    SdcardUploadTaskListResult queryUploadTasks() const;
    void runUploadTaskListMonitor(const SdcardUploadTaskListCallback &cb, uint32_t intervalMs) noexcept;
    void stopUploadTaskListThread();  // Requires taskListControlMutex_; not called by worker.

    // ── HTTP primitives ───────────────────────────────────────────────────

    std::string makeUrl(const std::string &endpoint) const;

    // GET with an absolute transfer timeout.
    // cancelFlag: per-operation flag (may be the shared quickOpCancelFlag_ for quick ops).
    std::string httpGet(const std::string &url, bool allowNotFound, long transferTimeoutMs,
                        const std::atomic<bool> &cancelFlag) const;

    // POST with an absolute transfer timeout.
    std::string httpPost(const std::string &url, long transferTimeoutMs,
                         const std::atomic<bool> &cancelFlag) const;

    // ── Download / upload helpers ─────────────────────────────────────────

    struct ChunkManifest {
        uint64_t              fileSize  = 0;
        uint64_t              chunkSize = 0;
        std::vector<uint64_t> chunkSizes;
    };

    struct DownloadedChunk {
        uint32_t    index     = 0;
        uint64_t    size      = 0;
        uint32_t    chunkCount = 0;
        uint64_t    fileSize  = 0;
        std::string md5Base64;
        std::string data;
    };

    ChunkManifest fetchChunkManifest(const std::string &devicePath,
                                     const std::atomic<bool> &cancelFlag) const;
    DownloadedChunk fetchChunk(const std::string &devicePath, uint32_t index,
                               const std::atomic<bool> &cancelFlag) const;

    // The progress sidecar records the verified chunk indexes. It is retained
    // after interruption so the next call downloads only missing chunks.
    std::vector<bool> loadChunkProgress(const std::string &progressPath,
                                        const ChunkManifest &manifest) const;
    void saveChunkProgress(const std::string &progressPath, const ChunkManifest &manifest,
                           const std::vector<bool> &verified) const;

    // Download a single file through the firmware chunk API.
    void downloadSingleFileToLocal(const std::string &devicePath, const std::string &localPath,
                                   SdcardDownloadProgressCallback cb,
                                   const std::atomic<bool> &cancelFlag) const;

    // ── Upload helpers (async task protocol) ─────────────────────────────

    struct UploadTaskStatus {
        std::string taskId;
        std::string statusStr;
        std::string fileName;
        int         percent    = 0;
        uint64_t    totalBytes = 0;
        uint64_t    sentBytes  = 0;
        int         doneFiles  = 0;
        int         totalFiles = 0;
        int         failFiles  = 0;
        int         errorCode  = 0;
        std::string errorMsg;
        std::string md5;        // base64-encoded MD5 of the current file (may be empty)
    };

    std::string      initiateUpload(const std::string &devicePath, const std::string &remoteUrl,
                                    const std::atomic<bool> &cancelFlag) const;
    UploadTaskStatus pollUploadStatus(const std::string &taskId,
                                      const std::atomic<bool> &cancelFlag) const;
    void             cancelUploadTask(const std::string &taskId) const noexcept;

    // ── Active-operation tracking (for cancel-all) ────────────────────────

    // Register a new operation's cancel flag; returns it back for chaining.
    std::shared_ptr<std::atomic<bool>> registerOp() const;

    // Remove a completed/failed operation's flag from the tracking list.
    void unregisterOp(const std::shared_ptr<std::atomic<bool>> &flag) const;

private:
    IDevice    *owner_;
    std::string deviceIp_;
    std::string baseUrl_;
    const UploadPolicy uploadPolicy_;

    // Cancel flag for quick synchronous ops (stat / list / delete).
    // Not used by download/upload — those have per-operation flags.
    mutable std::atomic<bool> quickOpCancelFlag_{ false };

    // Per-operation cancel flags for all in-progress downloads/uploads.
    // cancel() sets every flag in this list.
    mutable std::mutex                                         opsMutex_;
    mutable std::vector<std::shared_ptr<std::atomic<bool>>>   activeOps_;

    // Original per-device SDK slots. The firmware-queue branch never acquires
    // or releases these slots.
    mutable std::mutex uploadSlotMutex_;
    mutable std::condition_variable uploadSlotCv_;
    mutable int activeUploads_{ 0 };
    static constexpr int kMaxConcurrentUploads = 2;

    // Independent from upload cancellation. No self-reference is captured by
    // the joinable worker; the registering C handle stops it before release.
    std::mutex taskListControlMutex_;
    std::mutex taskListMutex_;
    std::condition_variable taskListCv_;
    std::thread taskListThread_;
    std::thread::id taskListThreadId_;
    bool taskListRunning_ = false;  // Protected by taskListMutex_.
    const void *taskListOwner_ = nullptr;
    std::atomic<bool> taskListStop_{ true };
};

}  // namespace libobsensor
