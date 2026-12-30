// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "sensor/SensorBase.hpp"

namespace libobsensor {

class RawDataSensor : public SensorBase {
public:
    RawDataSensor(IDevice *owner, const std::shared_ptr<ISourcePort> &backend);
    ~RawDataSensor() noexcept override;

    void start(std::shared_ptr<const StreamProfile> profile, FrameCallback callback) override;
    void stop() override;

private:
    std::shared_ptr<const StreamProfile> currentBackendStreamProfile_;
};

}  // namespace libobsensor
