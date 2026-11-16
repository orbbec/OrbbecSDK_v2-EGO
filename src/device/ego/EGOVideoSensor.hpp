// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include <cstdint>

#include "sensor/video/VideoSensor.hpp"

namespace libobsensor {

// EGO exposes an independent Orbbec vendor XU on each applicable UVC interface. VideoSensor's
// default implementation routes a stop property through the device-global PropertyServer, which
// can bind the property to a different UVC port. This class sends a configured stop property on the
// sensor's own backend port instead.
class EGOVideoSensor : public VideoSensor {
public:
    // EGO Pro uses SEI metadata without a firmware version gate.
    EGOVideoSensor(IDevice *owner, OBSensorType sensorType, const std::shared_ptr<ISourcePort> &backend, uint32_t stopStreamPropertyId,
                   bool enableSeiMetadata = false, bool checkSeiFirmwareVersion = true);
    ~EGOVideoSensor() noexcept override;

protected:
    void trySendStopStreamVendorCmd() override;
    void outputFrame(std::shared_ptr<Frame> frame) override;

private:
    uint32_t stopStreamPropertyId_;
    bool     enableSeiMetadata_;
    bool     checkSeiFirmwareVersion_;
    bool     seiMetadataSupportChecked_ = false;
    bool     seiMetadataSupported_ = false;
};

}  // namespace libobsensor
