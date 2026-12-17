// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "EGORecordingActionAccessor.hpp"

#include "common/DeviceSeriesInfo.hpp"
#include "exception/ObException.hpp"
#include "stream/StreamProfile.hpp"

#include <algorithm>

namespace libobsensor {

EGORecordingActionAccessor::EGORecordingActionAccessor(IDevice *owner, std::shared_ptr<IBasicPropertyAccessor> delegate)
    : owner_(owner), delegate_(std::move(delegate)) {}

void EGORecordingActionAccessor::setPropertyValue(uint32_t propertyId, const OBPropertyValue &value) {
    if(propertyId == OB_PROP_RECORDING_ACTION_INT && value.intValue == OB_RECORDING_ACTION_START && isStereoEgoDevice()) {
        const auto destination = owner_->getPropertyServer()->getPropertyValueT<int32_t>(OB_PROP_RECORDING_DESTINATION_INT, PROP_ACCESS_INTERNAL);
        if(destination == OB_RECORDING_DESTINATION_SD_CARD && isStereo60FpsPreviewActive()) {
            THROW_UNSUPPORTED_OPERATION_EXCEPTION("Cannot start SD card recording while EGO preview is running at 60 fps.");
        }
    }

    delegate_->setPropertyValue(propertyId, value);
}

void EGORecordingActionAccessor::getPropertyValue(uint32_t propertyId, OBPropertyValue *value) {
    delegate_->getPropertyValue(propertyId, value);
}

void EGORecordingActionAccessor::getPropertyRange(uint32_t propertyId, OBPropertyRange *range) {
    delegate_->getPropertyRange(propertyId, range);
}

bool EGORecordingActionAccessor::isStereoEgoDevice() const {
    const auto info = owner_->getInfo();
    if(!info) {
        return false;
    }

    const auto pid = info->pid_;
    return std::any_of(EGODevPids.begin(), EGODevPids.end(), [pid](const DeviceIdentifier &device) {
        return device.pid_ == pid;
    });
}

bool EGORecordingActionAccessor::isStereo60FpsPreviewActive() const {
    if(!owner_->isSensorExists(OB_SENSOR_COLOR_LEFT) || !owner_->isSensorExists(OB_SENSOR_COLOR_RIGHT)) {
        THROW_UNSUPPORTED_OPERATION_EXCEPTION("Cannot verify stereo EGO preview state before starting SD card recording.");
    }

    const auto leftSensor  = owner_->getSensor(OB_SENSOR_COLOR_LEFT);
    const auto rightSensor = owner_->getSensor(OB_SENSOR_COLOR_RIGHT);
    if(!leftSensor || !rightSensor || !leftSensor->isStreamActivated() || !rightSensor->isStreamActivated()) {
        return false;
    }

    const auto leftProfile  = leftSensor->getActivatedStreamProfile();
    const auto rightProfile = rightSensor->getActivatedStreamProfile();
    if(!leftProfile || !rightProfile || !leftProfile->is<VideoStreamProfile>() || !rightProfile->is<VideoStreamProfile>()) {
        THROW_UNSUPPORTED_OPERATION_EXCEPTION("Cannot verify stereo EGO preview profile before starting SD card recording.");
    }

    return leftProfile->as<VideoStreamProfile>()->getFps() == 60 && rightProfile->as<VideoStreamProfile>()->getFps() == 60;
}

}  // namespace libobsensor
