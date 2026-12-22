// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file CamParamsAPI.h
 * @brief High-level convenience API for camera parameter queries.
 *
 * Firmware/SDK entry point: per-camera queries and whole-device adaptation.
 */

#pragma once

#include "ConvertJsonValidate.h"
#include "ParamTransform.h"
#include "YamlSerialization.h"

#include <limits>
#include <string>
#include <vector>

namespace camadapt {

/**
 * @brief Get camera parameters for a specific camera ID and resolution.
 *
 * Matches @p width × @p height to one of the camera's modes, reads the original
 * calibration from @p calib, applies temperature compensation to the focal length when
 * @p runtimeTempC is finite (before the resolution transform, so it scales with the
 * mode), and transforms the intrinsics to the target resolution.
 *
 * @param config       convert.json configuration.
 * @param calib        Original calibration data (params.yaml).
 * @param cameraId     Camera ID to query.
 * @param width        Desired output width.
 * @param height       Desired output height.
 * @param runtimeTempC Runtime temperature in degC; NaN (default) = no compensation.
 * @param modelSetIndex Parameter set to read: 0 (default) = the primary `cameras` block of
 *        @p calib, 1.. = the alternative sets (see @ref modelSetCount).
 * @return CameraParams at the target resolution.
 * @throws std::invalid_argument if the camera or the mode is not found, if the model-set index
 *         is out of range (the message names the index and the count), if the camera's
 *         calibration is missing in that set, or if the calibration window cannot be anchored
 *         into the sensor frame (larger than the sensor, or an odd per-axis difference). A
 *         camera without a calibration temperature is NOT an error: its compensation silently
 *         does not take effect and the intrinsics stay uncompensated.
 */
CameraParams getCameraParams(const ConvertConfig &config, const CalibrationData &calib, const std::string &cameraId, int width, int height, double runtimeTempC = std::numeric_limits<double>::quiet_NaN(), size_t modelSetIndex = 0);

/**
 * @brief Get camera parameters for ALL cameras at the same output resolution.
 *
 * Batch convenience overload: @p width × @p height must be a mode of EVERY camera of
 * @p config — for a device whose cameras share one resolution. On a mixed device use
 * @ref adaptAllCameras(), which takes each camera's actual resolution and temperature.
 *
 * @param config       convert.json configuration.
 * @param calib        Original calibration data (params.yaml).
 * @param width        Desired output width (same for all cameras).
 * @param height       Desired output height (same for all cameras).
 * @param runtimeTempC Runtime temperature in degC (same for all cameras); NaN (default) = no compensation.
 * @return CalibrationData with exactly one adapted CameraParams per camera of @p config,
 *         in config order — ready for toYaml()/saveYamlFile(). Every alternative parameter set
 *         of @p calib is adapted the same way and returned under its own block name.
 * @throws std::invalid_argument if any camera or its mode is not found, or for any reason
 *         the single-camera overload throws — all-or-nothing: a camera that cannot be
 *         adapted fails the whole call.
 */
CalibrationData getCameraParams(const ConvertConfig &config, const CalibrationData &calib, int width, int height, double runtimeTempC = std::numeric_limits<double>::quiet_NaN());

// ============================================================================
// Per-camera runtime state handed in by the caller
// ============================================================================

/**
 * @brief One camera's runtime state, as supplied by the caller: the resolution this
 *        camera actually streams and the temperature it actually reads.
 *
 * Both values come from the caller — the streaming resolution is decided outside the
 * library and each sensor reads its own temperature — so neither may be a device-wide
 * default.
 */
struct CameraRuntimeState {
    std::string camera_id;      ///< Camera ID as it appears in convert.json (cam_0 …)
    int         width;          ///< Actual streaming width; must match one of THIS camera's modes
    int         height;         ///< Actual streaming height; must match one of THIS camera's modes
    double      temperature_c;  ///< Measured temperature in degC; NaN = no compensation for this camera
};

/**
 * @brief The runtime state of every camera of a device, matched by camera id.
 *
 * One entry is required per camera of the device (adaptAllCameras() throws otherwise),
 * and each entry's (width, height) must be a mode of that same camera.
 */
struct CameraRuntimeStateConfig {
    std::vector<CameraRuntimeState> cameras;  ///< One entry per camera of the device

    /**
     * @brief Set (or replace) one camera's runtime state.
     * @param cameraId      Camera id as it appears in convert.json.
     * @param width         Actual streaming width in pixels.
     * @param height        Actual streaming height in pixels.
     * @param temperatureC  Measured temperature in degC; NaN (default) = no compensation
     *                      for this camera.
     */
    void set(const std::string &cameraId, int width, int height, double temperatureC = std::numeric_limits<double>::quiet_NaN());

    /**
     * @brief Find one camera's runtime state.
     * @param cameraId  Camera id as it appears in convert.json.
     * @return Pointer to the entry, or nullptr when the table has no entry for the id.
     */
    const CameraRuntimeState *find(const std::string &cameraId) const;
};

/**
 * @brief Adapt every camera of a device in one call, each camera at its own actual
 *        streaming resolution and temperature.
 *
 * The whole-device entry point, for a device whose cameras share one resolution and for
 * one that mixes different sensor resolutions or mode sets. The caller supplies each
 * camera's state through @p runtimeStates; the library never chooses a target resolution
 * itself and never invents a temperature.
 *
 * The result carries exactly one CameraParams per camera of @p config, in config order,
 * or the call throws — a missing or unadaptable camera can never pass as a short result.
 * A NaN @ref CameraRuntimeState::temperature_c means no compensation for that camera; an
 * empty @p config returns an empty result.
 *
 * @param config        convert.json configuration.
 * @param calib         Original calibration data (params.yaml).
 * @param runtimeStates Per-camera runtime state (actual streaming resolution and measured
 *                      temperature): one entry per camera of @p config, or the call throws.
 * @return CalibrationData with exactly one adapted CameraParams per camera of @p config,
 *         in config order — ready for toYaml()/saveYamlFile(). Every alternative parameter set
 *         of @p calib is adapted the same way and returned under its own block name.
 * @throws std::invalid_argument if a camera of @p config has no entry in @p runtimeStates,
 *         if an entry names an id not in @p config, if the same id appears twice in
 *         either, if a camera has no modes, if (width × height) is not one of that
 *         camera's modes, or for any reason the single-camera overload throws (unknown
 *         camera, missing calibration, calibration window not anchorable into the sensor
 *         frame). A camera without a calibration temperature is NOT an error: its
 *         compensation silently does not take effect and its intrinsics stay uncompensated.
 */
CalibrationData adaptAllCameras(const ConvertConfig &config, const CalibrationData &calib,
                                const CameraRuntimeStateConfig &runtimeStates);

// ============================================================================
// Alternative parameter sets (a calibration file may describe the same cameras
// with several parameter sets: `cameras` = set 0, `cameras_ext1`, ... = sets 1..N)
// ============================================================================

/**
 * @brief One camera of a model set, for display / user choice.
 */
struct CameraModelInfo {
    std::string camera_id;         ///< Camera id (as in convert.json and params.yaml)
    std::string distortion_model;  ///< Distortion model of that camera in that set
};

/// Narrowing note: the set-selector for the params_imu.yaml camera block lives in
/// `YamlSerialization.h` (@ref camadapt::selectModelSetForImu), next to @ref camadapt::adaptDevice and
/// @ref camadapt::kModelSetAuto that consume it. It cannot be declared here: this header includes
/// `YamlSerialization.h`, so a declaration here would be invisible to `adaptDevice()`'s default
/// argument. The whole set family is still reachable through this header, which pulls that one in.

/**
 * @brief Number of parameter sets in @p calib: 1 for a single-set file, 1 + the extra sets otherwise.
 * @param calib  Calibration data (params_cam.yaml).
 * @return Number of selectable parameter sets; index 0 is always the primary `cameras` block.
 */
size_t modelSetCount(const CalibrationData &calib);

/**
 * @brief Block name of parameter set @p index.
 * @param calib  Calibration data (params_cam.yaml).
 * @param index  Parameter-set index; 0 = the primary `cameras` block.
 * @return "cameras" for index 0, else the block key exactly as the file writes it
 *         ("cameras_ext1", ...); a set built in memory without a key is reported as
 *         "cameras_ext<index>".
 * @throws std::invalid_argument if @p index is out of range (names the index and the count).
 */
std::string modelSetName(const CalibrationData &calib, size_t index);

/**
 * @brief Cameras of parameter set @p index (index 0 = the primary `cameras` block).
 * @param calib  Calibration data (params_cam.yaml).
 * @param index  Parameter-set index.
 * @return The set's cameras, in file order.
 * @throws std::invalid_argument if @p index is out of range (names the index and the count).
 */
const std::vector<CameraParams> &modelSetCameras(const CalibrationData &calib, size_t index);

/**
 * @brief Camera ids and distortion models of parameter set @p index, for display / user choice.
 * @param calib  Calibration data (params_cam.yaml).
 * @param index  Parameter-set index.
 * @return One entry per camera of that set, in file order.
 * @throws std::invalid_argument if @p index is out of range (names the index and the count).
 */
std::vector<CameraModelInfo> modelSetCameraInfo(const CalibrationData &calib, size_t index);

/**
 * @brief Check that every extra parameter set carries exactly the same camera ids as set 0.
 *
 * Pure query, never throws (a malformed file is reported, not rejected at parse time). A camera
 * that set 0 has and the set does not, a camera the set adds, and an empty set are errors whose
 * message names the camera and the set.
 *
 * @param calib  Calibration data (params_cam.yaml).
 * @return valid = true only when every set covers exactly the cameras of `cameras`; error codes:
 *         71 = empty set, 72 = camera missing from the set, 73 = camera only in the set.
 */
ValidateResult validateCameraModelSets(const CalibrationData &calib);

/**
 * @brief List all supported resolutions for a camera.
 * @param config    convert.json configuration.
 * @param cameraId  Camera ID to query.
 * @return List of supported output sizes.
 * @throws std::invalid_argument if camera not found.
 */
std::vector<Size> listSupportedResolutions(const ConvertConfig &config, const std::string &cameraId);

/**
 * @brief List the cameras that offer a given output resolution (config order).
 *
 * Pure query, never throws: an empty result means no camera offers it. To adapt each
 * camera at its own streaming resolution and temperature, use @ref adaptAllCameras().
 *
 * @param config  convert.json configuration.
 * @param width   Desired output width.
 * @param height  Desired output height.
 * @return Camera ids (as in convert.json) whose modes contain width × height.
 */
std::vector<std::string> listCamerasSupportingResolution(const ConvertConfig &config, int width, int height);

/**
 * @brief Get the algorithm library version string.
 *
 * @return Version string, e.g. "2.10.0".
 */
std::string getAlgorithmVersion();

}  // namespace camadapt