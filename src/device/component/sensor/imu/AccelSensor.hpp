// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "sensor/SensorBase.hpp"
#include "IStreamer.hpp"
#include <mutex>

namespace libobsensor {
class AccelSensor : public SensorBase {
public:
    AccelSensor(IDevice *owner, const std::shared_ptr<ISourcePort> &backend, const std::shared_ptr<IStreamer> &streamer,
                bool enableStreamStrategyValidation = false, OBSensorType type = OB_SENSOR_ACCEL, const StreamProfileList &profiles = {});
    ~AccelSensor() noexcept override;

    void start(std::shared_ptr<const StreamProfile> sp, FrameCallback callback) override;
    void stop() override;

private:
    std::shared_ptr<IStreamer> streamer_;
    bool                       enableStreamStrategyValidation_;
    std::mutex                 directionalLifecycleMutex_;
};
}  // namespace libobsensor
