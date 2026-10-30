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

namespace libobsensor {

class UsbFileServiceManager final : public ISdcardFileServiceManager,
                                    public std::enable_shared_from_this<UsbFileServiceManager> {
public:
    UsbFileServiceManager(IDevice *owner, std::shared_ptr<VendorPropertyAccessor> accessor);
    IDevice *getOwner() const override;
    SdcardFileInfo getFileInfo(const std::string &path) const override;
    std::vector<SdcardFileEntry> listFiles(const std::string &path, bool recursive) const override;
    void downloadToLocal(const std::string &, const std::string &, SdcardDownloadProgressCallback, bool) override;
    void downloadToUrl(const std::string &devicePath, const std::string &remoteUrl,
                       SdcardDownloadProgressCallback cb, bool async) override;
    void deleteFile(const std::string &path) const override;
    void cancel() noexcept override;

private:
    struct UploadOperation { std::atomic_bool cancelled{ false }; std::atomic_bool terminal{ false }; uint64_t taskId = 0; };
    enum { kMaxConcurrentUploads = 2 };
    std::vector<uint8_t> makePathRequest(const std::string &path) const;
    uint64_t startUpload(const std::string &path, const std::string &url) const;
    void runUpload(const std::string &path, const std::string &url, SdcardDownloadProgressCallback cb,
                   const std::shared_ptr<UploadOperation> &operation);
    void emit(const std::shared_ptr<UploadOperation> &operation, SdcardDownloadProgressCallback &cb,
              ob_sdcard_download_state state, const std::string &name, int percent, const std::string &md5, bool terminal = false) const;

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
