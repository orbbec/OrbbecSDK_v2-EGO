// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "EGOStreamStrategy.hpp"

#include "common/DeviceSeriesInfo.hpp"
#include "component/property/InternalProperty.hpp"
#include "exception/ObException.hpp"
#include "libobsensor/hpp/TypeHelper.hpp"
#include "logger/Logger.hpp"
#include "stream/StreamProfile.hpp"
#include "utils/PublicTypeHelper.hpp"
#include "utils/Utils.hpp"

#include <algorithm>
#include <cstring>

namespace libobsensor {

EGOStreamStrategy::EGOStreamStrategy(IDevice *owner) : DeviceComponentBase(owner) {}

void EGOStreamStrategy::validateStream(const std::shared_ptr<const StreamProfile> &profile) {
    validateStream(std::vector<std::shared_ptr<const StreamProfile>>{ profile });
}

void EGOStreamStrategy::validateStream(const std::vector<std::shared_ptr<const StreamProfile>> &profiles) {
    std::vector<std::shared_ptr<const StreamProfile>> profilesToValidate;
    profilesToValidate.reserve(profiles.size());

    for(const auto &profile: profiles) {
        profilesToValidate.push_back(profile);
    }

    if(profilesToValidate.empty()) {
        return;
    }

    const bool hasVideoProfile = std::any_of(profilesToValidate.begin(), profilesToValidate.end(), [](const std::shared_ptr<const StreamProfile> &profile) {
        return profile && profile->is<VideoStreamProfile>();
    });

    bool recording = false;
    try {
        recording = isRecording();
    }
    catch(const std::exception &e) {
        // Do not allow a video preview when the recording state cannot be verified. Non-video
        // streams retain the existing fallback behavior.
        if(!hasVideoProfile || !isStereoEgoDevice()) {
            LOG_WARN("failed to query SD recording state before stream start, allow streaming outside the stereo EGO video-preview restriction. reason: {}", e.what());
            return;
        }
        THROW_UNSUPPORTED_OPERATION_EXCEPTION(utils::string::to_string()
                                              << "Failed to query SD recording state before stream start; preview is not allowed. reason: " << e.what());
    }

    if(!recording) {
        return;
    }

    std::vector<OBInternalStreamProfile> recordingProfiles;
    try {
        recordingProfiles = fetchRecordingProfiles();
    }
    catch(const std::exception &e) {
        THROW_UNSUPPORTED_OPERATION_EXCEPTION(utils::string::to_string()
                                              << "Device is recording to SD card, but failed to get the recording profile list. reason: " << e.what());
    }

    if(recordingProfiles.empty()) {
        THROW_UNSUPPORTED_OPERATION_EXCEPTION("Device is recording to SD card, but the recording profile list is empty.");
    }

    // A stereo EGO device cannot provide a host preview while its SD recording
    // contains a 60 fps video stream. Reject video streams before applying the
    // normal profile-matching rules so this also covers a request for 30 fps.
    if(isStereo60FpsRecording(recordingProfiles) && hasVideoProfile) {
        THROW_UNSUPPORTED_OPERATION_EXCEPTION("The stereo EGO device cannot start a host video preview while recording to SD card at 60 fps.");
    }

    for(const auto &profile: profilesToValidate) {
        validateRecordingProfile(profile, recordingProfiles);
    }
}

void EGOStreamStrategy::markStreamActivated(const std::shared_ptr<const StreamProfile> &profile) {
    (void)profile;
}

void EGOStreamStrategy::markStreamDeactivated(const std::shared_ptr<const StreamProfile> &profile) {
    (void)profile;
}

bool EGOStreamStrategy::isRecording() const {
    auto propServer = getOwner()->getPropertyServer();
    return propServer->getPropertyValueT<bool>(OB_PROP_FW_RECORDING_STATE_BOOL, PROP_ACCESS_INTERNAL);
}

std::vector<OBInternalStreamProfile> EGOStreamStrategy::fetchRecordingProfiles() const {
    auto propServer = getOwner()->getPropertyServer();

    std::vector<uint8_t> data;
    propServer->getRawData(
        OB_RAW_DATA_FW_RECORDING_PROFILE_LIST,
        [&](OBDataTranState state, OBDataChunk *dataChunk) {
            if(state == DATA_TRAN_STAT_TRANSFERRING) {
                data.insert(data.end(), dataChunk->data, dataChunk->data + dataChunk->size);
            }
        },
        PROP_ACCESS_INTERNAL);

    if(data.empty()) {
        return {};
    }

    if(data.size() % sizeof(OBInternalStreamProfile) != 0) {
        THROW_INVALID_DATA_EXCEPTION("Invalid firmware recording profile list size");
    }

    std::vector<OBInternalStreamProfile> profiles(data.size() / sizeof(OBInternalStreamProfile));
    std::memcpy(profiles.data(), data.data(), data.size());
    return profiles;
}

bool EGOStreamStrategy::isStereo60FpsRecording(const std::vector<OBInternalStreamProfile> &recordingProfiles) const {
    if(!isStereoEgoDevice()) {
        return false;
    }

    return std::any_of(recordingProfiles.begin(), recordingProfiles.end(), [](const OBInternalStreamProfile &item) {
        const auto sensorType = static_cast<OBSensorType>(item.sensorType);
        return ob::TypeHelper::isVideoSensorType(sensorType) && item.profile.video.fps == 60;
    });
}

bool EGOStreamStrategy::isStereoEgoDevice() const {
    const auto info = getOwner()->getInfo();
    if(!info) {
        return false;
    }

    // EGODevPids is populated from the EGODeviceList configuration and contains
    // the dual-RGB EGO USB/network product IDs.
    const auto pid = info->pid_;
    return std::any_of(EGODevPids.begin(), EGODevPids.end(), [pid](const DeviceIdentifier &device) {
        return device.pid_ == pid;
    });
}

void EGOStreamStrategy::validateRecordingProfile(const std::shared_ptr<const StreamProfile> &profile,
                                                  const std::vector<OBInternalStreamProfile> &recordingProfiles) const {
    if(!profile) {
        return;
    }

    auto sensorType = utils::mapStreamTypeToSensorType(profile->getType());
    if(sensorType == OB_SENSOR_UNKNOWN) {
        return;
    }

    auto legacyImuType = sensorType;
    if(sensorType == OB_SENSOR_ACCEL_LEFT || sensorType == OB_SENSOR_ACCEL_RIGHT) {
        legacyImuType = OB_SENSOR_ACCEL;
    }
    else if(sensorType == OB_SENSOR_GYRO_LEFT || sensorType == OB_SENSOR_GYRO_RIGHT) {
        legacyImuType = OB_SENSOR_GYRO;
    }
    auto sameSensor = [sensorType, legacyImuType](const OBInternalStreamProfile &item) {
        return item.sensorType == static_cast<uint16_t>(sensorType) || item.sensorType == static_cast<uint16_t>(legacyImuType);
    };
    if(std::none_of(recordingProfiles.begin(), recordingProfiles.end(), sameSensor)) {
        // This sensor is not participating in the current SD recording and can be opened normally.
        return;
    }

    if(profile->is<VideoStreamProfile>()) {
        auto vsp          = profile->as<VideoStreamProfile>();
        auto width        = vsp->getWidth();
        auto height       = vsp->getHeight();
        auto fps          = vsp->getFps();
        auto reqFormat    = vsp->getFormat();
        auto formatFourcc = utils::obFormatToUvcFourcc(reqFormat);

        LOG_DEBUG("requested video profile: {}x{}@{}fps, formatFourcc=0x{:08X}", width, height, fps, formatFourcc);
        for(const auto &item: recordingProfiles) {
            if(sameSensor(item)) {
                LOG_DEBUG("SD recording video profile: {}x{}@{}fps, formatFourcc=0x{:08X}", item.profile.video.width, item.profile.video.height,
                          item.profile.video.fps, item.profile.video.formatFourcc);
            }
        }

        // EgoDepth's Depth stream shares the depth endpoint with the firmware recorder.
        // Only resolution must match the active recording profile; frame rate and
        // pixel format are intentionally not constrained for this stream.
        if(profile->getType() == OB_STREAM_DEPTH) {
            const auto matched = std::any_of(recordingProfiles.begin(), recordingProfiles.end(), [&](const OBInternalStreamProfile &item) {
                return sameSensor(item) && item.profile.video.width == width && item.profile.video.height == height;
            });
            if(matched) {
                return;
            }

            THROW_UNSUPPORTED_OPERATION_EXCEPTION(
                utils::string::to_string() << "Device is recording to SD card. The Depth stream resolution must match the SD recording profile. requested="
                                           << width << "x" << height);
        }

        // H265 (0x48323635) and HEVC (0x48455643) are the same codec with different FourCC spellings.
        // Firmware may report either; treat them as equivalent.
        auto isSameVideoFormat = [](OBFormat a, OBFormat b) {
            if(a == b) return true;
            return (a == OB_FORMAT_H265 || a == OB_FORMAT_HEVC) && (b == OB_FORMAT_H265 || b == OB_FORMAT_HEVC);
        };

        auto matched = std::any_of(recordingProfiles.begin(), recordingProfiles.end(), [&](const OBInternalStreamProfile &item) {
            auto itemFormat = utils::uvcFourccToOBFormat(item.profile.video.formatFourcc);
            return sameSensor(item) && item.profile.video.width == width && item.profile.video.height == height && item.profile.video.fps == fps
                   && isSameVideoFormat(reqFormat, itemFormat);
        });
        if(matched) {
            return;
        }

        THROW_UNSUPPORTED_OPERATION_EXCEPTION(
            utils::string::to_string() << "Device is recording to SD card. The video stream profile must match the SD recording profile. stream="
                                       << utils::obStreamToStr(profile->getType()) << ", requested=" << width << "x" << height << "@" << fps
                                       << "fps, format=" << utils::obFormatToStr(vsp->getFormat()));
    }

    if(profile->is<AccelStreamProfile>()) {
        auto accel          = profile->as<AccelStreamProfile>();
        auto fullScaleRange = static_cast<uint16_t>(accel->getFullScaleRange());
        auto sampleRate     = static_cast<uint16_t>(accel->getSampleRate());

        auto matched = std::any_of(recordingProfiles.begin(), recordingProfiles.end(), [&](const OBInternalStreamProfile &item) {
            return sameSensor(item) && item.profile.accel.fullScaleRange == fullScaleRange && item.profile.accel.sampleRate == sampleRate;
        });
        if(matched) {
            return;
        }

        THROW_UNSUPPORTED_OPERATION_EXCEPTION(
            utils::string::to_string() << "Device is recording to SD card. The IMU stream profile must match the SD recording profile. stream="
                                       << utils::obStreamToStr(profile->getType()) << ", sampleRate=" << utils::obImuRateToStr(accel->getSampleRate())
                                       << ", fullScaleRange=" << utils::AccelFullScaleRangeToStr(accel->getFullScaleRange()));
    }

    if(profile->is<GyroStreamProfile>()) {
        auto gyro           = profile->as<GyroStreamProfile>();
        auto fullScaleRange = static_cast<uint16_t>(gyro->getFullScaleRange());
        auto sampleRate     = static_cast<uint16_t>(gyro->getSampleRate());

        auto matched = std::any_of(recordingProfiles.begin(), recordingProfiles.end(), [&](const OBInternalStreamProfile &item) {
            return sameSensor(item) && item.profile.gyro.fullScaleRange == fullScaleRange && item.profile.gyro.sampleRate == sampleRate;
        });
        if(matched) {
            return;
        }

        THROW_UNSUPPORTED_OPERATION_EXCEPTION(
            utils::string::to_string() << "Device is recording to SD card. The IMU stream profile must match the SD recording profile. stream="
                                       << utils::obStreamToStr(profile->getType()) << ", sampleRate=" << utils::obImuRateToStr(gyro->getSampleRate())
                                       << ", fullScaleRange=" << utils::GyroFullScaleRangeToStr(gyro->getFullScaleRange()));
    }

    if(profile->is<MagStreamProfile>()) {
        auto mag            = profile->as<MagStreamProfile>();
        auto fullScaleRange = static_cast<uint16_t>(mag->getFullScaleRange());
        auto sampleRate     = static_cast<uint16_t>(mag->getSampleRate());

        auto matched = std::any_of(recordingProfiles.begin(), recordingProfiles.end(), [&](const OBInternalStreamProfile &item) {
            return sameSensor(item) && item.profile.mag.fullScaleRange == fullScaleRange && item.profile.mag.sampleRate == sampleRate;
        });
        if(matched) {
            return;
        }

        THROW_UNSUPPORTED_OPERATION_EXCEPTION(
            utils::string::to_string() << "Device is recording to SD card. The IMU stream profile must match the SD recording profile. stream="
                                       << utils::obStreamToStr(profile->getType()) << ", sampleRate=" << utils::obImuRateToStr(mag->getSampleRate())
                                       << ", fullScaleRange=" << utils::MagFullScaleRangeToStr(mag->getFullScaleRange()));
    }
}

}  // namespace libobsensor
