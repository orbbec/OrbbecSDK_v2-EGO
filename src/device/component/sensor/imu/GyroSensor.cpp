// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "GyroSensor.hpp"
#include "ImuStreamer.hpp"
#include "IDevice.hpp"
#include "ISensorStreamStrategy.hpp"
#include "property/InternalProperty.hpp"
#include "stream/StreamProfileFactory.hpp"
#include "utils/PublicTypeHelper.hpp"

namespace libobsensor {

#pragma pack(1)
typedef struct {
    uint32_t         num;
    OBGyroSampleRate odr[16];
} GyroSampleRateList;

typedef struct {
    uint32_t             num;
    OBGyroFullScaleRange fs[16];
} GyroFullScaleRangeList;
#pragma pack()

GyroSensor::GyroSensor(IDevice *owner, const std::shared_ptr<ISourcePort> &backend, const std::shared_ptr<IStreamer> &streamer,
                         bool enableStreamStrategyValidation, OBSensorType type, const StreamProfileList &profiles)
    : SensorBase(owner, type, backend),
      streamer_(streamer),
      enableStreamStrategyValidation_(enableStreamStrategyValidation) {
    if(!profiles.empty()) {
        setStreamProfileList(profiles);
        return;
    }
    auto propServer = owner->getPropertyServer();

    auto gyroSampleRateList     = propServer->getStructureDataT<GyroSampleRateList>(OB_STRUCT_GET_GYRO_PRESETS_ODR_LIST);
    auto gyroFullScaleRangeList = propServer->getStructureDataT<GyroFullScaleRangeList>(OB_STRUCT_GET_GYRO_PRESETS_FULL_SCALE_LIST);

    auto lazySensor = std::make_shared<LazySensor>(owner, type);
    const auto streamType = utils::mapSensorTypeToStreamType(type);
    for(uint32_t i = 0; i < gyroSampleRateList.num; i++) {
        for(uint32_t j = 0; j < gyroFullScaleRangeList.num; j++) {
            auto gyro_odr = gyroSampleRateList.odr[i];
            auto gyro_fs  = gyroFullScaleRangeList.fs[j];
            if(gyro_odr == 0 || gyro_fs == 0) {
                continue;
            }

            auto profile = std::make_shared<GyroStreamProfile>(lazySensor, gyro_fs, gyro_odr, streamType);
            streamProfileList_.emplace_back(profile);
        }
    }

    if(propServer->isPropertySupported(OB_PROP_GYRO_ODR_INT, PROP_OP_READ, PROP_ACCESS_INTERNAL)
       && propServer->isPropertySupported(OB_PROP_GYRO_FULL_SCALE_INT, PROP_OP_READ, PROP_ACCESS_INTERNAL)) {
        auto currentSampleRate = propServer->getPropertyValueT<OBGyroSampleRate>(OB_PROP_GYRO_ODR_INT);
        auto currentFullScale  = propServer->getPropertyValueT<OBGyroFullScaleRange>(OB_PROP_GYRO_FULL_SCALE_INT);
        auto defaultProfile    = std::make_shared<GyroStreamProfile>(lazySensor, currentFullScale, currentSampleRate, streamType);
        updateDefaultStreamProfile(defaultProfile);
    }

    LOG_DEBUG("GyroSensor is created!");
}

GyroSensor::~GyroSensor() noexcept {
    if(isStreamActivated()) {
        TRY_EXECUTE(stop());
    }
    LOG_DEBUG("GyroSensor is destroyed");
}

void GyroSensor::start(std::shared_ptr<const StreamProfile> sp, FrameCallback callback) {
    std::unique_lock<std::mutex> lifecycle(directionalLifecycleMutex_, std::defer_lock);
    if(getSensorType() != OB_SENSOR_GYRO) {
        ImuStreamer::validateDirectionalControlThread();
        if(!lifecycle.try_lock()) {
            THROW_WRONG_API_CALL_SEQUENCE_EXCEPTION("Directional IMU sensor is changing stream state");
        }
        if(isStreamActivated()) {
            THROW_WRONG_API_CALL_SEQUENCE_EXCEPTION("Directional IMU sensor is already started");
        }
        if(!sp || sp->getType() != utils::mapSensorTypeToStreamType(getSensorType())) {
            THROW_INVALID_PARAM_EXCEPTION("IMU profile belongs to a different sensor");
        }
    }
    // validate device state
    validateDeviceState(sp);

    auto owner = getOwner();
    if(enableStreamStrategyValidation_) {
        auto strategy = owner->getComponentT<ISensorStreamStrategy>(OB_DEV_COMPONENT_SENSOR_STREAM_STRATEGY, false);
        if(strategy) {
            strategy->validateStream(sp);
        }
    }

    activatedStreamProfile_ = sp;
    frameCallback_          = callback;
    updateStreamState(STREAM_STATE_STARTING);

    std::weak_ptr<GyroSensor> weakSelf = std::static_pointer_cast<GyroSensor>(shared_from_this());
    BEGIN_TRY_EXECUTE({
        if(getSensorType() == OB_SENSOR_GYRO) {
            auto propServer = owner->getPropertyServer();
            auto typedProfile = sp->as<GyroStreamProfile>();
            propServer->setPropertyValueT(OB_PROP_GYRO_ODR_INT, static_cast<int>(typedProfile->getSampleRate()));
            propServer->setPropertyValueT(OB_PROP_GYRO_FULL_SCALE_INT, static_cast<int>(typedProfile->getFullScaleRange()));
            propServer->setPropertyValueT(OB_PROP_GYRO_SWITCH_BOOL, true);
        }
        streamer_->startStream(sp, [weakSelf](std::shared_ptr<Frame> frame) {
            auto self = weakSelf.lock();
            if(!self || (self->streamState_ != STREAM_STATE_STREAMING && self->streamState_ != STREAM_STATE_STARTING)) {
                return;
            }
            self->updateStreamState(STREAM_STATE_STREAMING);
            self->outputFrame(frame);
        });
    })
    CATCH_EXCEPTION_AND_EXECUTE({
        activatedStreamProfile_.reset();
        frameCallback_ = nullptr;
        updateStreamState(STREAM_STATE_START_FAILED);
        throw;
    })
}

void GyroSensor::stop() {
    const bool directional = getSensorType() != OB_SENSOR_GYRO;
    std::unique_lock<std::mutex> lifecycle(directionalLifecycleMutex_, std::defer_lock);
    if(directional) {
        ImuStreamer::validateDirectionalControlThread();
        if(!lifecycle.try_lock()) {
            THROW_WRONG_API_CALL_SEQUENCE_EXCEPTION("Directional IMU sensor is changing stream state");
        }
        if(!activatedStreamProfile_) {
            return;
        }
    }
    updateStreamState(STREAM_STATE_STOPPING);
    try {
        streamer_->stopStream(activatedStreamProfile_);
    }
    catch(...) {
        if(directional) {
            updateStreamState(STREAM_STATE_STOPPED);
            activatedStreamProfile_.reset();
            frameCallback_ = nullptr;
        }
        throw;
    }
    if(!directional) {
        getOwner()->getPropertyServer()->setPropertyValueT(OB_PROP_GYRO_SWITCH_BOOL, false);
    }
    updateStreamState(STREAM_STATE_STOPPED);
    if(directional) {
        activatedStreamProfile_.reset();
        frameCallback_ = nullptr;
    }
}

}  // namespace libobsensor
