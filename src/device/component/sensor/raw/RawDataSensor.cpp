// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "RawDataSensor.hpp"

#include "IDevice.hpp"
#include "ISensorStreamStrategy.hpp"
#include "exception/ObException.hpp"
#include "logger/Logger.hpp"
#include "stream/StreamProfileFactory.hpp"

namespace libobsensor {

RawDataSensor::RawDataSensor(IDevice *owner, const std::shared_ptr<ISourcePort> &backend)
    : SensorBase(owner, OB_SENSOR_RAW_DATA, backend) {
    auto port = std::dynamic_pointer_cast<IVideoStreamPort>(backend_);
    if(!port) {
        THROW_INVALID_PARAM_EXCEPTION("Backend is not a valid RTSP stream port for RawDataSensor");
    }

    StreamProfileList profiles;
    profiles.push_back(StreamProfileFactory::createStreamProfile(OB_STREAM_RAW_DATA, OB_FORMAT_RAW_DATA));
    setStreamProfileList(profiles);
    enableTimestampAnomalyDetection(false);
    disableStreamRecovery();
}

RawDataSensor::~RawDataSensor() noexcept {
    try {
        stop();
    }
    catch(const std::exception &e) {
        LOG_ERROR("Exception occurred while destroying RawDataSensor: {}", e.what());
    }
}

void RawDataSensor::start(std::shared_ptr<const StreamProfile> profile, FrameCallback callback) {
    LOG_INFO("Start RAW DATA sensor stream: {}", profile);
    validateDeviceState(profile);

    auto strategy = owner_->getComponentT<ISensorStreamStrategy>(OB_DEV_COMPONENT_SENSOR_STREAM_STRATEGY, false);
    if(strategy) {
        strategy->validateStream(profile);
        strategy->markStreamActivated(profile);
    }

    activatedStreamProfile_ = profile;
    currentBackendStreamProfile_ = profile;
    frameCallback_ = callback;
    updateStreamState(STREAM_STATE_STARTING);

    auto port = std::dynamic_pointer_cast<IVideoStreamPort>(backend_);
    try {
        port->startStream(profile, [this](std::shared_ptr<Frame> frame) {
            if(streamState_ != STREAM_STATE_STARTING && streamState_ != STREAM_STATE_STREAMING) {
                return;
            }
            updateStreamState(STREAM_STATE_STREAMING);
            outputFrame(frame);
        });
    }
    catch(...) {
        if(strategy) {
            strategy->markStreamDeactivated(profile);
        }
        activatedStreamProfile_.reset();
        currentBackendStreamProfile_.reset();
        frameCallback_ = nullptr;
        updateStreamState(STREAM_STATE_START_FAILED);
        throw;
    }
}

void RawDataSensor::stop() {
    if(!isStreamActivated()) {
        return;
    }

    LOG_INFO("Stop RAW DATA sensor stream");
    updateStreamState(STREAM_STATE_STOPPING);
    auto port = std::dynamic_pointer_cast<IVideoStreamPort>(backend_);
    if(port && currentBackendStreamProfile_) {
        TRY_EXECUTE(port->stopStream(currentBackendStreamProfile_));
    }

    auto strategy = owner_->getComponentT<ISensorStreamStrategy>(OB_DEV_COMPONENT_SENSOR_STREAM_STRATEGY, false);
    if(strategy && activatedStreamProfile_) {
        TRY_EXECUTE(strategy->markStreamDeactivated(activatedStreamProfile_));
    }

    updateStreamState(STREAM_STATE_STOPPED);
    activatedStreamProfile_.reset();
    currentBackendStreamProfile_.reset();
    frameCallback_ = nullptr;
}

}  // namespace libobsensor
