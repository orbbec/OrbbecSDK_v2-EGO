// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "IDeviceComponent.hpp"
#include "libobsensor/h/ObTypes.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace libobsensor {

struct SdcardFileInfo {
    bool     exists      = false;
    bool     isDir       = false;
    uint64_t size        = 0;
    bool     hasDuration = false;
    uint64_t durationMs  = 0;
};

struct SdcardFileEntry {
    std::string name;
    bool        isDir = false;
    uint64_t    size  = 0;
};

using SdcardDownloadProgressCallback =
    std::function<void(ob_sdcard_download_state state, const std::string &fileName,
                       int percent, const std::string &md5)>;

struct SdcardUploadTaskInfo {
    std::string taskId;
    std::string filePath;
    ob_sdcard_upload_task_state state = OB_SDCARD_UPLOAD_TASK_PENDING;
    int32_t percent = 0;
    std::string md5Base64;
};

struct SdcardUploadTaskListResult {
    bool querySuccess = true;
    std::vector<SdcardUploadTaskInfo> tasks;
    int32_t queryErrorCode = 0;
    std::string queryErrorMessage;
};

using SdcardUploadTaskListCallback = std::function<void(const SdcardUploadTaskListResult &)>;

class ISdcardFileServiceManager : public IDeviceComponent {
public:
    ~ISdcardFileServiceManager() override = default;

    virtual SdcardFileInfo getFileInfo(const std::string &path) const = 0;
    virtual std::vector<SdcardFileEntry> listFiles(const std::string &path, bool recursive) const = 0;
    virtual void downloadToLocal(const std::string &devicePath, const std::string &localPath,
                                 SdcardDownloadProgressCallback cb, bool async) = 0;
    virtual void downloadToUrl(const std::string &devicePath, const std::string &remoteUrl,
                               SdcardDownloadProgressCallback cb, bool async) = 0;
    virtual void deleteFile(const std::string &path) const = 0;
    virtual void cancel() noexcept = 0;

    // Owner identifies the registering C device handle; cleanup cannot stop a
    // registration installed later by another handle for the same device.
    virtual void setUploadTaskListCallback(SdcardUploadTaskListCallback cb, uint32_t intervalMs, const void *owner) {
        (void)intervalMs;
        (void)owner;
        if(cb) THROW_UNSUPPORTED_OPERATION_EXCEPTION("Active upload-task enumeration is not supported by this connection");
    }
    virtual void stopUploadTaskListCallback(const void *owner) {
        (void)owner;
    }
};

}  // namespace libobsensor
