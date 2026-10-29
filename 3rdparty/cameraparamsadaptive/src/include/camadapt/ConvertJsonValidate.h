// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file ConvertJsonValidate.h
 * @brief convert.json validation — JSON format, field values, and consistency checks.
 */

#pragma once

#include "FileIo.h"
#include "ImageTransform.h"
#include "Types.h"

#include <string>

namespace camadapt {

/**
 * @brief Validate a convert.json string comprehensively.
 *
 * Runs format, field-value and consistency checks in sequence and returns the first error. Enforces
 * the `format_version` support window (2.2 .. 2.5); outside it, or not `major.minor` -> error code
 * 63. A `file_type = "params"` body that does not hash to its own `body_fingerprint`, or lacks the
 * field -> error code 62: the body was edited, truncated or half-flashed.
 *
 * @param jsonContent  Raw JSON string content of convert.json.
 * @return ValidateResult with valid=true if all checks pass.
 */
ValidateResult validateConvertJson(const std::string &jsonContent);

/**
 * @brief Validate JSON syntax/format only.
 *
 * Comment-tolerant (JSONC): line and block comments are accepted and skipped.
 *
 * @param jsonContent  Raw JSON string content.
 * @return ValidateResult with valid=true if the JSON is well-formed.
 */
ValidateResult validateJsonFormat(const std::string &jsonContent);

/**
 * @brief Parse a convert.json string into a ConvertConfig.
 *
 * Reads the flat field layout (file_type, fingerprint and the mode-level lock included) with
 * comment tolerance; the caller normally validates the content first.
 *
 * @param jsonContent  Raw JSON string content.
 * @return Parsed ConvertConfig.
 * @throws std::invalid_argument on malformed JSON.
 */
ConvertConfig parseConvertJson(const std::string &jsonContent);

/**
 * @brief Validate field values in a parsed ConvertConfig.
 *
 * Checks width > 0, height > 0, rotate ∈ {0, 90, 180, 270}, crop within the sensor bounds, unique
 * output resolutions per camera, unique mode names, unique camera ids (duplicate ids would be
 * collapsed by the id-keyed SensorSizeConfig / ModuleIdConfig), file_type ∈ {"config", "params"},
 * lock is a bool, etc.
 *
 * @param config  Parsed ConvertConfig.
 * @return ValidateResult with valid=true if all fields are valid.
 */
ValidateResult validateFieldValues(const ConvertConfig &config);

/**
 * @brief Validate the consistency equation for each mode.
 *
 * Verifies width = round(crop_width × eff_scale_x) and height = round(crop_height × eff_scale_y),
 * with eff_scale = scale × skipping_factor × binning_factor, the width/height swap applied for
 * 90°/270° rotations, and the crop staying within the sensor bounds.
 *
 * @param config  Parsed ConvertConfig.
 * @return ValidateResult with valid=true if all modes are consistent.
 */
ValidateResult validateConsistency(const ConvertConfig &config);

/**
 * @brief Load and parse a convert.json from a file path.
 *
 * Reads the file via @ref readTextFile and parses it with @ref parseConvertJson, so annotated
 * (JSONC) config files are accepted; the caller normally validates the result afterwards.
 *
 * @param path  Path to convert.json.
 * @return Parsed ConvertConfig.
 * @throws std::invalid_argument on malformed JSON; std::runtime_error on unreadable file.
 */
ConvertConfig parseConvertConfigFile(const std::string &path);

/**
 * @brief Validate every camera against the actual sensor resolution of *that* camera.
 *
 * For a device that mixes sensor resolutions, the actual resolutions are handed in per camera id.
 * Each camera's declared sensor_size must equal its own; a camera with no entry, or an entry naming
 * an unknown camera, is reported too (error code 60).
 *
 * @param config             Parsed ConvertConfig.
 * @param actualSensorSizes  Actual resolution of every camera, keyed by camera id.
 * @return ValidateResult with valid=true if every camera matches its own sensor.
 */
ValidateResult validateConfigSensor(const ConvertConfig &config, const SensorSizeConfig &actualSensorSizes);

/**
 * @brief Validate the config against a single sensor resolution (all cameras equal).
 *
 * Convenience overload for the homogeneous case.
 *
 * @param config            Parsed ConvertConfig.
 * @param actualSensorSize  Actual sensor resolution [width, height], shared by all cameras.
 * @return ValidateResult with valid=true if all cameras match the actual sensor.
 */
ValidateResult validateConfigSensor(const ConvertConfig &config, const Size &actualSensorSize);

/**
 * @brief Validate that the calibration image fits the sensor as a centred window.
 *
 * The calibration (params_cam.yaml) may be taken at the sensor's full resolution or on a **centred
 * sub-window** with no scaling. Every camera's image_width/image_height must therefore satisfy
 * `calibration ≤ sensor` with an **even** per-axis difference, so the centring offset used by
 * @ref anchorCalibrationToSensor is an integer; a window larger than the sensor, or an odd
 * difference, is error code 61.
 *
 * @param calib       Parsed calibration data (params_cam.yaml).
 * @param sensorSize  Sensor resolution [width, height] (config or actual sensor).
 * @return ValidateResult with valid=true if every camera's image size is admissible.
 */
ValidateResult validateCalibrationSensor(const CalibrationData &calib, const Size &sensorSize);

/**
 * @brief Validate every camera's calibration window against that camera's own sensor.
 *
 * Per-camera form of the check above: a camera with no entry in @p actualSensorSizes cannot be
 * checked and is reported with error code 61.
 *
 * @param calib              Parsed calibration data (params_cam.yaml).
 * @param actualSensorSizes  Actual resolution of every camera, keyed by camera id.
 * @return ValidateResult with valid=true if every camera's image size is admissible.
 */
ValidateResult validateCalibrationSensor(const CalibrationData &calib, const SensorSizeConfig &actualSensorSizes);

/**
 * @brief Validate that a config belongs to the device that is actually running (multi-product).
 *
 * A firmware image may embed several convert_config.json candidates and must pick the right one;
 * the PID alone is usually not enough, because several product models share one PID and differ only
 * by the per-camera module model, so both are checked:
 *
 *   · config.pid must be present and equal @p pid            -> error code 64
 *   · every camera's config.module must equal the reported module -> error code 65
 *     (missing module on either side, a camera with no report, or an unknown camera id)
 *
 * Comparison ignores case, surrounding spaces and a leading "0x". Both fields take part in the
 * semantic fingerprint, so a params file generated for another product is rejected by the
 * fingerprint check as well.
 *
 * @param config   Parsed convert_config.json candidate.
 * @param pid      PID reported by the device (e.g. "0x1201").
 * @param modules  Module model of every camera, reported by the device.
 * @return ValidateResult with valid=true when the config belongs to this device.
 */
ValidateResult validateConfigIdentity(const ConvertConfig &config, const std::string &pid,
                                      const ModuleIdConfig &modules);

/**
 * @brief Pick the config that belongs to the device out of the firmware's candidates.
 *
 * Multi-product convenience: the index of the candidate matching the device identity (see
 * @ref validateConfigIdentity), or -1 when none matches. The library keeps NO list of products —
 * the caller supplies the candidates, so a new PID / module model never requires a library change.
 *
 * @param candidates  All convert_config.json candidates embedded in the firmware.
 * @param pid         PID reported by the device.
 * @param modules     Module model of every camera, reported by the device.
 * @return Index into @p candidates, or -1 when none of them belongs to this device.
 */
int selectConfigByDevice(const std::vector<ConvertConfig> &candidates, const std::string &pid,
                         const ModuleIdConfig &modules);

/**
 * @brief Optional safety net: validate the read-out orientation declared in the config.
 *
 * For callers that additionally want to catch a mis-authored `readout_orientation`, this compares
 * the config's declaration with the state read back from the hardware and never mutates the config.
 * A mismatch is error code 66: `readout_orientation` selects which crop region firmware feeds the
 * pipeline (mapCropToReadoutFrame()), so a wrong value costs nothing visually but shifts every
 * intrinsic of that mode. Use applyReadoutStates() when the state is only known at runtime: it
 * writes the actual state into the in-memory config (never the flash file), which changes the
 * fingerprint so the regenerated params record the real state.
 *
 * @param config  Parsed convert_config.json (or convert_params.json).
 * @param actual  Read-out state read back from the hardware, one entry per camera.
 * @return ValidateResult with valid=true when the config matches the hardware.
 */
ValidateResult validateReadoutOrientation(const ConvertConfig &config, const ReadoutStateConfig &actual);

}  // namespace camadapt
