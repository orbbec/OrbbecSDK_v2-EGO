// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "DeviceBase.hpp"
#include "frameprocessor/FrameProcessor.hpp"

namespace libobsensor {

// Six-RGB EGO device.  The device exposes no depth or IR sensors.
class EGO6BDevice : public DeviceBase {
public:
    explicit EGO6BDevice(const std::shared_ptr<const IDeviceEnumInfo> &info);
    ~EGO6BDevice() noexcept override;

    std::vector<std::shared_ptr<IFilter>> createRecommendedPostProcessingFilters(OBSensorType type) override;

private:
    void init() override;
    void initSensorList();
    void initProperties();
    void initSensorStreamProfile(const std::shared_ptr<ISensor> &sensor);
    void fetchDeviceInfo() override;

private:
    uint64_t deviceTimeFreq_ = 1000000;
    uint64_t frameTimeFreq_  = 1000000;
};

}  // namespace libobsensor
