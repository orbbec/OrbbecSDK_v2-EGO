// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file ConvertJsonGen.h
 * @brief convert.json generation: convert_config.json (config) and convert_params.json (params).
 *
 * convert_config.json (file_type "config") is the authored input; convert_params.json
 * (file_type "params") is derived from it with the adaptive crop computation and the semantic
 * fingerprint.
 */

#pragma once

#include "FileIo.h"
#include "ImageTransform.h"
#include "Types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace camadapt {

/**
 * @brief Generate a complete convert_config.json (file_type "config").
 *
 * For each camera spec and each target resolution, computes the optimal crop/scale parameters for
 * the desired output. The result carries file_type = "config" and an empty fingerprint.
 *
 * @param cameraSpecs  Camera sensor specifications.
 * @param resolutions  Target output resolutions.
 * @return Complete ConvertConfig for all cameras.
 */
ConvertConfig generateConvertJson(const std::vector<CameraConfig> &cameraSpecs, const std::vector<Size> &resolutions);

/**
 * @brief Append a new resolution mode to an existing convert.json.
 *
 * For each camera in the existing config, computes the optimal parameters for the new resolution.
 *
 * @param existing       Existing ConvertConfig.
 * @param newResolution  New resolution to add.
 * @return Updated ConvertConfig with the new mode appended.
 */
ConvertConfig appendMode(const ConvertConfig &existing, const Size &newResolution);

/**
 * @brief Compute the semantic fingerprint of a config.
 *
 * Hashes the semantic fields that must not change behind the firmware's back:
 *  - top level: `format_version`, `pid`;
 *  - per camera: `id`, `name`, `module`, `sensor_width`/`sensor_height`, `temp_coeff` (quantized to
 *    1e-6 so floating-point noise does not move the hash) and `readout_orientation`
 *    (mirror/flip);
 *  - per mode: `name`, width, height, crop x/y/width/height, `rotate`, `mirror`, `flip`,
 *    `skipping`, `binning`, `lock`.
 *  - optional: time-shift window, IMU compensation arrays, and `exposure_center_aligned` only when true.
 *
 * Excluded: `scale_x`/`scale_y` (floating point), `description` and the fingerprint itself.
 * Deterministic FNV-1a 64-bit.
 *
 * @param config  Config to hash.
 * @return Hex-encoded 64-bit fingerprint string.
 */
std::string computeFingerprint(const ConvertConfig &config);

/**
 * @brief Generate a convert_params.json from a convert_config.json.
 *
 * A copy of the config with file_type = "params" and the fingerprint filled in, whose lock=false
 * modes have been adapted: base modes (scale==1.0 && skipping==0 && binning==0) recompute
 * crop_x/crop_y by centering the calibration principal point, and derived modes (the rest) match a
 * base mode by (crop size + orientation) and inherit its crop_x/crop_y.
 *
 * @param config             Parsed convert_config.json (file_type "config").
 * @param calib              Calibration data used to centre the principal point.
 * @param actualSensorSizes  Actual sensor resolution of **every** camera, keyed by id; a device may
 *                           mix sensor resolutions, so the declared sensor_size is checked per
 *                           camera and the crop is clamped against that camera's own sensor.
 * @return ConvertConfig with file_type "params", fingerprint, and adapted crops.
 * @throws std::invalid_argument on missing cameras/modes, on a camera whose actual resolution is
 *         not reported or differs from the declared one, or on an inadmissible calibration window.
 */
ConvertConfig generateParamsJson(const ConvertConfig &config, const CalibrationData &calib,
                                 const SensorSizeConfig &actualSensorSizes);

/**
 * @brief As above, but records the firmware-reported exposure-centre state in the params file.
 *
 * `convert_config.json` always carries `exposure_center_aligned = false`; the firmware passes
 * the actual device state here. The returned `convert_params.json` records it, so the SDK uses
 * that value (not the config default) when it later writes params_imu.yaml.
 */
ConvertConfig generateParamsJson(const ConvertConfig &config, const CalibrationData &calib,
                                 const SensorSizeConfig &actualSensorSizes, bool exposureCenterAligned);

/**
 * @brief Generate a convert_params.json for a device whose cameras share one sensor size.
 *
 * Convenience overload for the homogeneous case: @p sensorSize is handed in for every camera and
 * must equal the declared sensor_size.
 *
 * @param config       Parsed convert_config.json (file_type "config").
 * @param calib        Calibration data used to centre the principal point.
 * @param sensorSize   Actual sensor resolution; must equal the declared sensor_size.
 * @return ConvertConfig with file_type "params", fingerprint, and adapted crops.
 * @throws std::invalid_argument on missing cameras/modes or sensor mismatch.
 */
ConvertConfig generateParamsJson(const ConvertConfig &config, const CalibrationData &calib, const Size &sensorSize);

/** @brief Homogeneous-sensor overload with the firmware-reported exposure-centre state. */
ConvertConfig generateParamsJson(const ConvertConfig &config, const CalibrationData &calib, const Size &sensorSize,
                                 bool exposureCenterAligned);

/**
 * @brief Serialize a ConvertConfig to its flat convert.json representation.
 *
 * Top-level format_version/file_type/fingerprint/description/cameras; each mode carries the flat
 * width/height/crop_x/crop_y/crop_width/crop_height/scale_x/scale_y/rotate/mirror/flip/skipping/
 * binning/lock fields.
 *
 * @param config  Config to serialize.
 * @param pretty  Pretty-print (2-space indent) when true.
 * @return JSON string.
 */
std::string toJsonString(const ConvertConfig &config, bool pretty = true);

/**
 * @brief Serialize a ConvertConfig and write it to a file.
 *
 * Serializes via @ref toJsonString, then writes with @ref writeTextFile; used to produce
 * convert_config.json and convert_params.json.
 *
 * @param path    Output file path.
 * @param config  Config to serialize.
 * @param pretty  Pretty-print (2-space indent) when true.
 * @return true on success, false on write failure.
 */
bool saveConvertConfigFile(const std::string &path, const ConvertConfig &config, bool pretty = true);

}  // namespace camadapt