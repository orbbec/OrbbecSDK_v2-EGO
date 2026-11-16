// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "sensor/video/VideoSensor.hpp"

namespace libobsensor {

class EGONetVideoSensor : public VideoSensor {
public:
    // SEI parsing preserves the existing receive path unless assembly is explicitly requested.
    EGONetVideoSensor(IDevice *owner, OBSensorType sensorType, const std::shared_ptr<ISourcePort> &backend, bool checkSeiFirmwareVersion = true,
                      bool assembleH26xAccessUnits = false);
    ~EGONetVideoSensor() noexcept override;

    void start(std::shared_ptr<const StreamProfile> sp, FrameCallback callback) override;

protected:
    void outputFrame(std::shared_ptr<Frame> frame) override;

private:
    bool checkSeiFirmwareVersion_;
    bool assembleH26xAccessUnits_;
    bool seiMetadataSupported_ = false;
};

}  // namespace libobsensor
