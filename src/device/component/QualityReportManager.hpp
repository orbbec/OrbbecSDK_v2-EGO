// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "DeviceComponentBase.hpp"
#include "libobsensor/h/DataAcquisitionDevice.h"

#include <atomic>
#include <mutex>
#include <thread>

namespace libobsensor {

class QualityReportManager : public DeviceComponentBase {
public:
    explicit QualityReportManager(IDevice *owner) : DeviceComponentBase(owner) {}
    ~QualityReportManager() noexcept override;

    void start(ob_quality_report_packet_callback callback, void *userData);
    void stop();

private:
    void exportReports(ob_quality_report_packet_callback callback, void *userData) noexcept;

    std::mutex        mutex_;
    std::thread       worker_;
    std::atomic<bool> cancelled_{ false };
};

}  // namespace libobsensor
