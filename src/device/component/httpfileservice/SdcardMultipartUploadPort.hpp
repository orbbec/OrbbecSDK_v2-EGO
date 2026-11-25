// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "IDeviceComponent.hpp"
#include "libobsensor/h/DataAcquisitionDevice.h"

#include <memory>
#include <string>

namespace Json {
class Value;
}

namespace libobsensor {

class VendorPropertyAccessor;
struct SdcardFileInfo;

class SdcardMultipartUploadPort final : public IDeviceComponent {
public:
    static constexpr int      minimumFirmwareVersion = 10214;
    static constexpr uint64_t maxPartSize            = 64ULL * 1024 * 1024;

    SdcardMultipartUploadPort(IDevice *owner, std::string deviceIp);
    SdcardMultipartUploadPort(IDevice *owner, std::shared_ptr<VendorPropertyAccessor> accessor);

    IDevice *getOwner() const override;

    const ob_sdcard_upload_result *submitUpload(const char *uploadOrderId, const char *path, uint64_t fileSize, const ob_sdcard_upload_signed_part *parts,
                                                uint32_t partCount) const;
    const ob_sdcard_upload_result *queryUpload(const char *uploadOrderId, const ob_sdcard_upload_query_options *options) const;
    const ob_sdcard_upload_result *cancelUpload(const char *uploadOrderId) const;
    static void                    freeResult(const ob_sdcard_upload_result *result);

    SdcardFileInfo getFileInfo(const std::string &path) const;

private:
    enum class Operation { Submit, Query, Cancel };

    const ob_sdcard_upload_result *exchange(Operation operation, Json::Value request) const;
    std::string                    exchangeHttp(const std::string &path, const std::string &request) const;
    std::string                    exchangeUsb(std::string request) const;

    IDevice                                *owner_;
    std::string                             baseUrl_;
    std::shared_ptr<VendorPropertyAccessor> accessor_;
};

}  // namespace libobsensor
