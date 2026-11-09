// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "sensor/video/VideoSensor.hpp"

namespace libobsensor {

class EGONetVideoSensor : public VideoSensor {
public:
    EGONetVideoSensor(IDevice *owner, OBSensorType sensorType, const std::shared_ptr<ISourcePort> &backend);
    ~EGONetVideoSensor() noexcept override;

    void start(std::shared_ptr<const StreamProfile> sp, FrameCallback callback) override;

protected:
    void outputFrame(std::shared_ptr<Frame> frame) override;

private:
    bool seiMetadataSupported_ = false;
};

}  // namespace libobsensor
