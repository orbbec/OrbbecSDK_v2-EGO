// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "AccelSensor.hpp"
#include "ImuStreamer.hpp"
#include "IDevice.hpp"
#include "ISensorStreamStrategy.hpp"
#include "property/InternalProperty.hpp"
#include "stream/StreamProfileFactory.hpp"
#include "utils/PublicTypeHelper.hpp"

namespace libobsensor {

#pragma pack(1)
typedef struct {
    uint32_t          num;
    OBAccelSampleRate odr[16];
} AccelSampleRateList;

typedef struct {
    uint32_t              num;
    OBAccelFullScaleRange fs[16];
} AccelFullScaleRangeList;
#pragma pack()

AccelSensor::AccelSensor(IDevice *owner, const std::shared_ptr<ISourcePort> &backend, const std::shared_ptr<IStreamer> &streamer,
                         bool enableStreamStrategyValidation, OBSensorType type, const StreamProfileList &profiles)
    : SensorBase(owner, type, backend),
      streamer_(streamer),
      enableStreamStrategyValidation_(enableStreamStrategyValidation) {
    if(!profiles.empty()) {
        setStreamProfileList(profiles);
        return;
    }
    auto propServer = owner->getPropertyServer();

    auto accelSampleRateList     = propServer->getStructureDataT<AccelSampleRateList>(OB_STRUCT_GET_ACCEL_PRESETS_ODR_LIST);
    auto accelFullScaleRangeList = propServer->getStructureDataT<AccelFullScaleRangeList>(OB_STRUCT_GET_ACCEL_PRESETS_FULL_SCALE_LIST);

    auto lazySensor = std::make_shared<LazySensor>(owner, type);
    const auto streamType = utils::mapSensorTypeToStreamType(type);
    for(uint32_t i = 0; i < accelSampleRateList.num; i++) {
        for(uint32_t j = 0; j < accelFullScaleRangeList.num; j++) {
            auto accel_odr = accelSampleRateList.odr[i];
            auto accel_fs  = accelFullScaleRangeList.fs[j];
            if(accel_odr == 0 || accel_fs == 0) {
                continue;
            }

            auto profile = std::make_shared<AccelStreamProfile>(lazySensor, accel_fs, accel_odr, streamType);
            streamProfileList_.emplace_back(profile);
        }
    }

    if(propServer->isPropertySupported(OB_PROP_ACCEL_ODR_INT, PROP_OP_READ, PROP_ACCESS_INTERNAL)
       && propServer->isPropertySupported(OB_PROP_ACCEL_FULL_SCALE_INT, PROP_OP_READ, PROP_ACCESS_INTERNAL)) {
        auto currentSampleRate = propServer->getPropertyValueT<OBAccelSampleRate>(OB_PROP_ACCEL_ODR_INT);
        auto currentFullScale  = propServer->getPropertyValueT<OBAccelFullScaleRange>(OB_PROP_ACCEL_FULL_SCALE_INT);
        auto defaultProfile    = std::make_shared<AccelStreamProfile>(lazySensor, currentFullScale, currentSampleRate, streamType);
        updateDefaultStreamProfile(defaultProfile);
    }

    LOG_DEBUG("AccelSensor is created!");
}

AccelSensor::~AccelSensor() noexcept {
    if(isStreamActivated()) {
        TRY_EXECUTE(stop());
    }
    LOG_DEBUG("AccelSensor is destroyed");
}

void AccelSensor::start(std::shared_ptr<const StreamProfile> sp, FrameCallback callback) {
    std::unique_lock<std::mutex> lifecycle(directionalLifecycleMutex_, std::defer_lock);
    if(getSensorType() != OB_SENSOR_ACCEL) {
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

    std::weak_ptr<AccelSensor> weakSelf = std::static_pointer_cast<AccelSensor>(shared_from_this());
    BEGIN_TRY_EXECUTE({
        if(getSensorType() == OB_SENSOR_ACCEL) {
            auto propServer = owner->getPropertyServer();
            auto typedProfile = sp->as<AccelStreamProfile>();
            propServer->setPropertyValueT(OB_PROP_ACCEL_ODR_INT, static_cast<int>(typedProfile->getSampleRate()));
            propServer->setPropertyValueT(OB_PROP_ACCEL_FULL_SCALE_INT, static_cast<int>(typedProfile->getFullScaleRange()));
            propServer->setPropertyValueT(OB_PROP_ACCEL_SWITCH_BOOL, true);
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

void AccelSensor::stop() {
    const bool directional = getSensorType() != OB_SENSOR_ACCEL;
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
        getOwner()->getPropertyServer()->setPropertyValueT(OB_PROP_ACCEL_SWITCH_BOOL, false);
    }
    updateStreamState(STREAM_STATE_STOPPED);
    if(directional) {
        activatedStreamProfile_.reset();
        frameCallback_ = nullptr;
    }
}

}  // namespace libobsensor
