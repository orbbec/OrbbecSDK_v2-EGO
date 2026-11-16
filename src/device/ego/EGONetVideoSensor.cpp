// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "EGONetVideoSensor.hpp"

#include "EGOSeiMetadataParser.hpp"
#if defined(BUILD_NET_PAL)
#include "ethernet/RTSPStreamPort.hpp"
#endif

namespace libobsensor {

EGONetVideoSensor::EGONetVideoSensor(IDevice *owner, OBSensorType sensorType, const std::shared_ptr<ISourcePort> &backend, bool checkSeiFirmwareVersion,
                                   bool assembleH26xAccessUnits)
    : VideoSensor(owner, sensorType, backend), checkSeiFirmwareVersion_(checkSeiFirmwareVersion), assembleH26xAccessUnits_(assembleH26xAccessUnits) {}

EGONetVideoSensor::~EGONetVideoSensor() noexcept = default;

void EGONetVideoSensor::start(std::shared_ptr<const StreamProfile> sp, FrameCallback callback) {
    seiMetadataSupported_ = !checkSeiFirmwareVersion_ || getOwner()->getFirmwareVersionInt() >= 10206;
#if defined(BUILD_NET_PAL)
    auto rtspPort = std::dynamic_pointer_cast<RTSPStreamPort>(backend_);
    if(rtspPort) {
        rtspPort->setH26xAccessUnitAssemblyEnabled(seiMetadataSupported_ && assembleH26xAccessUnits_);
    }
#endif
    VideoSensor::start(sp, callback);
}

void EGONetVideoSensor::outputFrame(std::shared_ptr<Frame> frame) {
    if(seiMetadataSupported_) {
        EGOSeiMetadata metadata;
        if(EGOSeiMetadataParser::parse(frame->getData(), frame->getDataSize(), frame->getFormat(), &metadata)) {
            applyEGOSeiMetadata(*frame, metadata);
        }
    }
    VideoSensor::outputFrame(std::move(frame));
}

}  // namespace libobsensor
