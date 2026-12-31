// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "EgoImuCalibYamlAccessor.hpp"

#include "property/InternalProperty.hpp"
#include "exception/ObException.hpp"
#include "logger/Logger.hpp"

#include "camadapt/ConvertJsonValidate.h"
#include "camadapt/ParamTransform.h"
#include "camadapt/YamlSerialization.h"

#include <cmath>
#include <fstream>

namespace libobsensor {

namespace {

std::vector<uint8_t> readAllRawData(const std::shared_ptr<IRawDataAccessor> &rawAccessor, uint32_t propertyId) {
    std::vector<uint8_t> data;
    rawAccessor->getRawData(propertyId, [&](OBDataTranState state, OBDataChunk *dataChunk) {
        if(state == DATA_TRAN_STAT_TRANSFERRING && dataChunk && dataChunk->data && dataChunk->size > 0) {
            data.insert(data.end(), dataChunk->data, dataChunk->data + dataChunk->size);
        }
    });
    return data;
}

camadapt::Distortion convertImuDistortionToCamadapt(const camadapt::CameraImuParams &imuParams) {
    camadapt::Distortion distortion{};
    distortion.model = imuParams.distortion_model;
    distortion.k1    = 0.0;
    distortion.k2    = 0.0;
    distortion.k3    = 0.0;
    distortion.k4    = 0.0;
    distortion.k5    = 0.0;
    distortion.k6    = 0.0;
    distortion.p1    = 0.0;
    distortion.p2    = 0.0;

    const auto &coeffs = imuParams.distortion_coeffs;
    if(coeffs.size() > 0) distortion.k1 = coeffs[0];
    if(coeffs.size() > 1) distortion.k2 = coeffs[1];
    if(coeffs.size() > 2) distortion.k3 = coeffs[2];
    if(coeffs.size() > 3) distortion.k4 = coeffs[3];
    if(coeffs.size() > 4) distortion.k5 = coeffs[4];
    if(coeffs.size() > 5) distortion.k6 = coeffs[5];
    if(coeffs.size() > 6) distortion.p1 = coeffs[6];
    if(coeffs.size() > 7) distortion.p2 = coeffs[7];

    return distortion;
}

const camadapt::CameraMode &selectMasterMode(const camadapt::CameraConfig &masterCam,
                                             const camadapt::CameraImuParams &imuParams) {
    for(const auto &mode : masterCam.modes) {
        if(mode.output_size.width == imuParams.resolution.width && mode.output_size.height == imuParams.resolution.height) {
            return mode;
        }
    }

    LOG_WARN("No convert mode matches raw IMU yaml resolution {}x{} for master camera {}. Fallback to first mode {}x{}.",
             imuParams.resolution.width, imuParams.resolution.height, masterCam.id,
             masterCam.modes.front().output_size.width, masterCam.modes.front().output_size.height);
    return masterCam.modes.front();
}
}  // namespace

EgoImuCalibYamlAccessor::EgoImuCalibYamlAccessor(std::shared_ptr<IRawDataAccessor> rawAccessor) : rawAccessor_(std::move(rawAccessor)) {
    if(!rawAccessor_) {
        THROW_INVALID_PARAM_EXCEPTION("EgoImuCalibYamlAccessor requires a valid raw accessor");
    }
}

void EgoImuCalibYamlAccessor::getRawData(uint32_t propertyId, GetDataCallback callback) {
    if(propertyId != OB_RAW_DATA_IMU_CALIB_YAML) {
        rawAccessor_->getRawData(propertyId, callback);
        return;
    }

    auto rawImuYamlBytes      = readRawProperty(OB_RAW_DATA_IMU_CALIB_YAML);
    auto convertParamsRawJson = readRawProperty(OB_RAW_DATA_CONVERT_PARAMS);

    if(rawImuYamlBytes.empty()) {
        THROW_INVALID_DATA_EXCEPTION("OB_RAW_DATA_IMU_CALIB_YAML is empty");
    }
    if(convertParamsRawJson.empty()) {
        THROW_INVALID_DATA_EXCEPTION("OB_RAW_DATA_CONVERT_PARAMS is empty");
    }

    const std::string rawImuYaml(rawImuYamlBytes.begin(), rawImuYamlBytes.end());
    const std::string convertParamsJson(convertParamsRawJson.begin(), convertParamsRawJson.end());

    const auto        convertedImuYaml = convertImuYamlForUser(rawImuYaml, convertParamsJson);

    if(!callback) {
        return;
    }

    OBDataChunk chunk{};
    chunk.data         = reinterpret_cast<uint8_t *>(const_cast<char *>(convertedImuYaml.data()));
    chunk.size         = static_cast<uint32_t>(convertedImuYaml.size());
    chunk.offset       = 0;
    chunk.fullDataSize = static_cast<uint32_t>(convertedImuYaml.size());
    callback(DATA_TRAN_STAT_TRANSFERRING, &chunk);

    chunk.data   = nullptr;
    chunk.size   = 0;
    chunk.offset = chunk.fullDataSize;
    callback(DATA_TRAN_STAT_DONE, &chunk);
}

void EgoImuCalibYamlAccessor::setRawData(uint32_t propertyId, const std::vector<uint8_t> &data) {
    (void)propertyId;
    (void)data;
    THROW_UNSUPPORTED_OPERATION_EXCEPTION("OB_RAW_DATA_IMU_CALIB_YAML is read-only");
}

std::vector<uint8_t> EgoImuCalibYamlAccessor::readRawProperty(uint32_t propertyId) const {
    return readAllRawData(rawAccessor_, propertyId);
}

std::string EgoImuCalibYamlAccessor::convertImuYamlForUser(const std::string &rawImuYaml, const std::string &convertParamsJson) const {
    auto validateResult = camadapt::validateConvertJson(convertParamsJson);
    if(!validateResult.valid) {
        THROW_INVALID_DATA_EXCEPTION("Invalid convert params json (code=" + std::to_string(validateResult.error_code)
                                     + "): " + validateResult.error_message);
    }

    auto convertConfig = camadapt::parseConvertJson(convertParamsJson);
    if(convertConfig.cameras.empty()) {
        THROW_INVALID_DATA_EXCEPTION("convert params json has no cameras");
    }

    auto imuParams = camadapt::parseImuYaml(rawImuYaml);

    const auto &masterCamera = convertConfig.cameras.front();
    if(masterCamera.modes.empty()) {
        THROW_INVALID_DATA_EXCEPTION("Master camera has no modes in convert params");
    }

    camadapt::CameraParams rawMasterCamera{};
    rawMasterCamera.camera_id                = masterCamera.id;
    rawMasterCamera.camera_name              = masterCamera.name;
    rawMasterCamera.image_size               = imuParams.resolution;
    rawMasterCamera.intrinsics               = imuParams.intrinsics;
    rawMasterCamera.distortion               = convertImuDistortionToCamadapt(imuParams);
    rawMasterCamera.calibration_temperature  = std::numeric_limits<double>::quiet_NaN();

    const auto &masterMode = selectMasterMode(masterCamera, imuParams);
    auto adaptedMasterCam  = camadapt::computeCameraParams(rawMasterCamera, masterMode.transform);

    LOG_INFO("IMU yaml reoutput: exposure_center_aligned={}, time_shift_compat_present={}",
             convertConfig.exposure_center_aligned, convertConfig.time_shift_compat.present);

    // Keep camera<->IMU time shift behavior consistent with camadapt's
    // time_shift_compat_aligns_imu0_time_offset rules.
    auto adaptedImu = camadapt::reoutputImuParams(imuParams, adaptedMasterCam, masterMode.transform,
                                                  convertConfig.time_shift_compat,
                                                  convertConfig.exposure_center_aligned);

    return camadapt::toYaml(adaptedImu);
}

}  // namespace libobsensor
