// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file YamlSerialization.h
 * @brief YAML parsing and serialization for params_cam.yaml / params_imu.yaml.
 */

#pragma once

#include "ImageTransform.h"
#include "Types.h"

#include <string>

namespace camadapt {

/**
 * @brief Parse params_cam.yaml content into a CalibrationData structure.
 *
 * Only the camera sections are modeled. Everything else in the file - the leading comment block,
 * `calibration_info`, `environment` and any other top-level block the library does not know - is
 * kept verbatim in @ref CalibrationData::header_comment, so the generated file carries it
 * unchanged. The single value read out of the file-level blocks is
 * `environment.temperature`, which reaches @ref CameraParams::calibration_temperature for
 * temperature compensation.
 *
 * Output fidelity is recorded while parsing as well: the verbatim prefix
 * (@ref CalibrationData::header_comment) and, per camera, the string fields the source wrote in
 * double quotes (@ref CameraParams::quoted_fields).
 *
 * @param yamlContent  Raw YAML string content of params_cam.yaml.
 * @return Parsed CalibrationData.
 * @throws std::runtime_error on parse failure.
 */
CalibrationData parseParamsYaml(const std::string &yamlContent);

/**
 * @brief Serialize a single CameraParams to YAML string.
 * @param params  Camera parameters to serialize.
 * @return YAML formatted string.
 */
std::string toYaml(const CameraParams &params);

/**
 * @brief Serialize complete CalibrationData to YAML string.
 *
 * Output starts with @ref CalibrationData::header_comment - every non-camera byte of the source
 * file (comment header, `calibration_info`, `environment`, any other top-level block), verbatim -
 * then the camera sections. Output fidelity follows the source: that prefix is emitted byte for
 * byte, and every string field listed in @ref CameraParams::quoted_fields is written in double
 * quotes exactly as the source had it. Numbers, sequences and key names are unaffected, and a
 * value that cannot be written plain without changing its type stays quoted even when the source
 * had it bare.
 *
 * Because the prefix is carried through adaptation, a generated output_params_cam.yaml keeps the
 * calibration record and the environment block of the params_cam.yaml it came from. Re-parsing and
 * re-writing such a file is byte-stable, so nothing is lost on a second pass.
 *
 * @param data  Calibration data to serialize.
 * @return YAML formatted string.
 */
std::string toYaml(const CalibrationData &data);

/**
 * @brief Serialize and save CameraParams to a YAML file.
 *
 * Equivalent to `writeTextFile(path, toYaml(params))`: a one-camera `cameras:` block. A
 * @ref CameraParams carries no file-level prefix, so a source `calibration_info` block is NOT
 * written by this overload - use saveYamlFile(const std::string &, const CalibrationData &)
 * (or adaptAllCameras()/adaptDevice()) to keep it.
 *
 * @param path    File path to write (truncated if it exists).
 * @param params  Camera parameters to serialize.
 * @return true on success, false on failure.
 */
bool saveYamlFile(const std::string &path, const CameraParams &params);

/**
 * @brief Serialize and save complete CalibrationData to a YAML file.
 * @param path  File path to write (truncated if it exists).
 * @param data  Calibration data to serialize.
 * @return true on success, false on failure.
 */
bool saveYamlFile(const std::string &path, const CalibrationData &data);

/**
 * @brief Serialize and save CameraImuParams to a YAML file.
 *
 * Equivalent to `writeTextFile(path, toYaml(imu))`; the output carries the re-output
 * params_imu.yaml (cam0 + `imu0` passthrough + `gravity`).
 *
 * @param path  File path to write (truncated if it exists).
 * @param imu   Camera+IMU parameters to serialize.
 * @return true on success, false on failure.
 */
bool saveYamlFile(const std::string &path, const CameraImuParams &imu);

/**
 * @brief Parse params_imu.yaml content into a CameraImuParams structure.
 *
 * The camera block is the MASTER camera's block and is modeled whatever key the file spells
 * (`cam0`, `cam2`, ...); the key itself is not recorded - the re-output always emits `cam0`, because
 * the master camera is cam_0. The `imu0` block is captured verbatim as passthrough text.
 *
 * @note **The `imu0` "byte-identical" round-trip holds for LF input only.** The parser strips `\r`
 *       from every line and @ref toYaml(const CameraImuParams &) writes `\n`, so a CRLF source
 *       comes back with the same lines, keys, values and order - semantically identical - with the
 *       `\r` bytes normalized away (intentional: the library documents UTF-8 + LF output).
 *
 * @param yamlContent  Raw YAML string content of params_imu.yaml.
 * @return Parsed CameraImuParams (every field initialized: an unrecognized/absent camera block
 *         yields zeros, never indeterminate values).
 * @throws std::runtime_error on parse failure.
 */
CameraImuParams parseImuYaml(const std::string &yamlContent);

/**
 * @brief Serialize CameraImuParams to YAML string.
 *
 * The camera block is always emitted as `cam0` (the master camera is cam_0).
 *
 * @note The `imu0` block is emitted from @ref CameraImuParams::imu0_text, so it is byte-identical
 *       to the parsed source for **LF** input; a CRLF source differs only in the line endings
 *       (`\r` normalized away, semantics unchanged) - see @ref parseImuYaml().
 *
 * @param imu  Camera+IMU parameters to serialize.
 * @return YAML formatted string.
 */
std::string toYaml(const CameraImuParams &imu);

/**
 * @brief Parse the IMU's own intrinsics out of a params_imu.yaml content string.
 *
 * Read-only and purely additive: @ref CameraImuParams keeps `imu0` as verbatim passthrough text,
 * and the file format / `format_version` / every fingerprint are untouched.
 *
 * Mapping from params_imu.yaml:
 *  - `accel.noise_density` / `random_walk` / `reference_temp` <- `imu0.accelerometer.*`;
 *    `accel.bias[3]` <- `imu0.AccBias`; `accel.scale_misalignment[9]` <- `imu0.M_acc` (flattened
 *    row-major, used as-is: no transpose, no inverse); `accel.temp_slope[9]` <-
 *    `imu0.accelerometer.temp_slope`.
 *  - `accel.gravity[3]` <- **top-level** `gravity`, which is in the unified world frame
 *    (calibration-board plane 0), m/s^2 - **NOT the IMU frame**; an `imu0.gravity` key is not used.
 *  - `gyro.noise_density` / `random_walk` / `reference_temp` <- `imu0.gyroscope.*`;
 *    `gyro.bias[3]` <- `imu0.GyrBias`; `gyro.scale_misalignment[9]` <- `M_gyr * C_gyro_i` (matrix
 *    product, that order), flattened row-major; `gyro.temp_slope[9]` <- `imu0.gyroscope.temp_slope`.
 *  - `mag` / `has_mag`: no magnetometer in the file yet -> all zeros / false.
 *
 * `M_acc`, `M_gyr`, `C_gyro_i` and `temp_slope` each accept **both** spellings of a 3x3: three
 * `- [ a, b, c ]` rows, or one inline 9-number sequence `key: [ a, b, c, d, e, f, g, h, i ]`
 * (which may also wrap across lines).
 *
 * Correction models: `AccCalib = M_acc * AccRaw - AccBias`, `GyrCalib = M_gyr * (C_gyro_i * GyrRaw)
 * - GyroBias`. Missing keys are not an error: every `scale_misalignment` defaults to the identity
 * matrix, every `temp_slope` to zeros (no source key in the current files) and everything else to
 * 0. The remaining `imu0` keys (`imu_model`, `update_rate`, `T_imu_body`, `time_offset`, `Ma_gyr`,
 * unknown keys) are ignored here and preserved verbatim by @ref parseImuYaml.
 *
 * A **malformed 3x3** is rejected as a whole, never left partially filled: a row with a number
 * count other than 3, an inline sequence with a number count other than 9 and an inline sequence
 * left unterminated at end of file all throw. An unknown key inside the `accelerometer` /
 * `gyroscope` sub-block does **not** end it (only a dedent or a new known sub-block does), so keys
 * a future file adds do not shadow the recognised keys after them.
 *
 * @param yamlContent  Raw YAML string content of params_imu.yaml.
 * @return Parsed IMU intrinsics (every field always initialized).
 * @throws std::runtime_error on structurally malformed YAML - a malformed numeric value under a
 *         recognized key, an ill-formed 3x3 matrix or an unterminated inline sequence - always
 *         prefixed with `Line N: `, matching @ref parseImuYaml.
 */
ImuIntrinsics parseImuIntrinsics(const std::string &yamlContent);

/**
 * @brief Re-express one camera↔IMU time shift in the firmware's new timestamp scheme.
 *
 * Firmware used to stamp a frame at EoF (end of read-out) and now stamps it at F-Sync (frame
 * sync), which is EARLIER by the sensor's read-out time. For the same physical device the two
 * schemes therefore differ by @ref ImuTimeShiftCompat::readout_time.
 *
 * The rule is a WINDOW, not an unconditional offset, so that it is idempotent:
 *  - @ref ImuTimeShiftCompat::present == false -> the value is returned unchanged (legacy file,
 *    no migration declared);
 *  - |timeshift − value| <= range -> already new-scheme, returned unchanged;
 *  - otherwise -> an old-scheme value: `timeshift + readout_time`, which lands inside the window.
 *
 * Because the corrected value lands INSIDE the window, running this again (this library, then the
 * SDK, then after a reboot) never shifts twice - the second run is a no-op. The window is inclusive
 * at both ends, so a value sitting exactly on the edge counts as "already new-scheme".
 *
 * @param timeshiftCamImu  `timeshift_cam_imu` read from params_imu.yaml, in seconds.
 * @param compat           Window declared by convert_config.json (absent = no migration).
 * @return The time shift to write, in seconds.
 */
double applyImuTimeShiftCompat(double timeshiftCamImu, const ImuTimeShiftCompat &compat);

/**
 * @brief Clock information the per-IMU-rate compensation needs from params_imu.yaml.
 *
 * `formatVersion` is `calibration_info.format_version` of the TOP-LEVEL block a new-format file
 * carries. It is informational only: since 2.9.0 the per-rate compensation is applied to every
 * version (new production must match the shipped timeshift), so it no longer gates anything. It is
 * empty for every pre-2026-11 file. `updateRate` is `imu0.update_rate` in Hz, or -1 when the block
 * has no usable `update_rate` key.
 */
struct ImuClockInfo {
    ImuClockInfo() : formatVersion(), updateRate(-1) {}

    std::string formatVersion;  ///< calibration_info.format_version (informational; no longer gates compensation)
    int         updateRate;     ///< imu0.update_rate in Hz (-1 = absent or unparsable)
};

/**
 * @brief Read the clock information above out of a parsed params_imu.yaml.
 *
 * Both fields come from content that @ref parseImuYaml() deliberately keeps as passthrough text
 * (`extra_blocks` for the unmodeled top-level `calibration_info:` block, `imu0_text` for the
 * `imu0:` block), so no extra field is added to @ref CameraImuParams and the file's bytes never
 * change. Order inside the file is irrelevant: the field is matched by name.
 *
 * @param imu  Parsed params_imu.yaml content.
 * @return Format version (may be empty) and IMU rate (-1 when missing).
 */
ImuClockInfo readImuClockInfo(const CameraImuParams &imu);

/**
 * @brief Apply the per-IMU-rate timing compensation declared by convert_config.json.
 *
 * The firmware changed how the camera↔IMU delay is measured, so already-produced units need their
 * `timeshift_cam_imu` shifted by a rate-dependent amount (400 Hz -> -8.05 ms, 1000 Hz -> -3.97 ms
 * for the EGO-2 family). The config declares this as `imu_freq` + `compensate_value`; this function
 * adds the matching entry to a value that @ref applyImuTimeShiftCompat() has already migrated.
 *
 * The compensation is SKIPPED when @p compat declares none (empty @ref ImuTimeShiftCompat::imu_freq)
 * and when @p clock carries `calibration_info.format_version` >= 2.0: a new-format params_imu.yaml
 * means a newly produced unit on the new firmware, which needs no migration at all.
 *
 * @param timeshiftCamImu Time shift after the window migration, in seconds.
 * @param compat          Config compensation declaration (empty arrays = none).
 * @param clock           Format version + IMU rate read from the params_imu.yaml.
 * @return The compensated time shift, in seconds.
 * @throws std::runtime_error when compensation IS declared, the file is old-format, and
 *         `imu0.update_rate` is missing/unparsable or has no entry in @ref ImuTimeShiftCompat::imu_freq.
 *         A silent fallback here would ship a wrong offset, so this is a hard error.
 */
double applyImuFrequencyCompensation(double timeshiftCamImu, const ImuTimeShiftCompat &compat,
                                     const ImuClockInfo &clock);

/**
 * @brief Re-output params_imu.yaml data after the master camera changes.
 *
 * Updates the camera block's intrinsics and resolution from the freshly computed master-camera
 * parameters and applies the mode orientation (rotate/mirror/flip only) to T_cam_imu:
 * T_cam_imu' = O_3d × T_cam_imu. The distortion, imu0 block and gravity are passed through
 * unchanged (byte-identical for **LF** input; a CRLF source differs only in the line endings,
 * `\r` normalized away, semantics unchanged - see @ref parseImuYaml()).
 *
 * When @p timeShiftCompat declares a window (@ref ImuTimeShiftCompat::present), the time shift is
 * additionally migrated by @ref applyImuTimeShiftCompat(), and the `imu0.time_offset` line is
 * aligned to the SAME value the camera block will show - `toYaml()` writes `timeshift_cam_imu` with
 * 6 fixed decimals, so the alignment targets that 1 µs quantum, which keeps both keys carrying the
 * same number and keeps the block byte-stable when the written file is fed in again. The calibration
 * tool writes that offset twice (`cam0.timeshift_cam_imu` and `imu0.time_offset`; they are
 * byte-identical in every shipped file), so correcting only one of them would leave the written file
 * contradicting itself, and the consumers that read `time_offset` (Kalibr-style IMU chains) would
 * still see the old scheme. The alignment is unconditional (a `time_offset` that differed from the
 * camera offset is brought in line), but it never invents the key, never touches a deeper
 * `time_offset` of a sub-block, and a line that already carries the target value is left
 * byte-identical. With no window declared, the `imu0` block stays byte-for-byte what it was.
 *
 * When @p timeShiftCompat also declares the per-IMU-rate compensation
 * (@ref ImuTimeShiftCompat::imu_freq), @ref applyImuFrequencyCompensation() is applied AFTER the
 * window migration, unless the params_imu.yaml is new-format (`calibration_info.format_version`
 * >= 2.0). That second step is **not idempotent** for legacy-format files - feeding the written
 * file back in shifts it once more - which is accepted: the library always consumes the calibration
 * tool's file, never its own output.
 *
 * **The window is optional (defaulted 4th argument).** Omitting it - or passing the window of a
 * config that declares none - reproduces the pre-2.6.2 behaviour byte for byte: the time shift
 * travels through untouched and the `imu0` block stays exactly what it was. Callers that hold a
 * config simply pass `config.time_shift_compat`.
 *
 * @param original       Current params_imu.yaml content. Its camera block is re-emitted as `cam0`;
 *                       the master camera is cam_0, so no key has to be supplied.
 * @param newCam0        Computed camera parameters at the new resolution/orientation.
 * @param orientation    Mode transform whose rotate/mirror/flip defines O_3d.
 * @param timeShiftCompat Optional camera↔IMU time-shift window / per-rate compensation
 *                       (default: none = legacy passthrough).
 * @return Updated CameraImuParams.
 * @throws std::runtime_error when the compensation is declared but the params_imu.yaml has no usable
 *         `imu0.update_rate` or the rate has no matching `imu_freq` entry (see
 *         @ref applyImuFrequencyCompensation()).
 */
CameraImuParams reoutputImuParams(const CameraImuParams &original, const CameraParams &newCam0,
                                  const ImageTransform &orientation,
                                  const ImuTimeShiftCompat &timeShiftCompat = ImuTimeShiftCompat());

// ============================================================================
// Whole-device adaptation + params_imu.yaml refresh in one call
// ============================================================================

// adaptDevice() takes the caller's per-camera runtime table by reference; its full definition
// lives in CamParamsAPI.h (which includes this header), so a forward declaration is enough here.
struct CameraRuntimeStateConfig;

/// Whole-device result of one adaptation call: adapted camera parameters plus params_imu.yaml
/// already refreshed for the master camera (which is always cam_0).
struct AdaptedDevice {
    CalibrationData cameras;  ///< Adapted parameters (all model sets mirrored, same block names/order)
    CameraImuParams imu;      ///< params_imu.yaml with the cam0 block refreshed
};

/// Sentinel for @ref adaptDevice()'s `modelSetIndex`: pick the parameter set that the
/// params_imu.yaml camera block actually belongs to (see @ref selectModelSetForImu).
constexpr size_t kModelSetAuto = static_cast<size_t>(-1);

/**
 * @brief Which parameter set of @p calib the params_imu.yaml camera block belongs to.
 *
 * A file with several parameter sets (`cameras` + `cameras_ext1`, …) describes the same cameras with
 * DIFFERENT lens models - e.g. one set `KB`, the other `kb10` - so the IMU block, which repeats the
 * master camera's intrinsics AND its distortion model, says which one it was written from. Picking
 * set 0 unconditionally would copy the wrong intrinsics into `output_params_imu.yaml` and leave the
 * block inconsistent (set-0 intrinsics next to the set-1 distortion model it keeps verbatim).
 *
 * Selection rule, in order:
 *  1. candidates = the sets whose @p masterCameraId camera declares the SAME distortion model
 *     (ASCII case-insensitive, so "KB10" and "kb10" are the same model);
 *  2. exactly one candidate -> it; several -> the one whose intrinsics are closest to the block's
 *     (relative error); none matching the model (or no model in the block) -> the closest by
 *     intrinsics among all sets.
 *  3. nothing usable (no such camera in any set) -> `calib.modelSetCount()`, i.e. "no match", which
 *     callers treat as "keep the legacy set 0".
 *
 * Distortion COEFFICIENTS are deliberately not compared: params_imu.yaml stores them in the
 * calibration tool's own flat order (e.g. `[k1, k2, p1, p2, k3, k4]`) while params_cam.yaml stores
 * them keyed by name, so a coefficient-by-coefficient comparison would be meaningless. A single-set
 * calibration always yields 0.
 *
 * (Why here and not in CamParamsAPI.h next to modelSetCount(): `kModelSetAuto` is this header's
 * sentinel for adaptDevice()'s default argument, and CamParamsAPI.h includes this one - putting the
 * declaration there would make it invisible to adaptDevice() itself.)
 *
 * @param calib          Parsed params_cam.yaml (set 0 = `cameras`, 1.. = alternative sets).
 * @param imu            Parsed params_imu.yaml (its camera block carries the model + intrinsics).
 * @param masterCameraId Camera id of the IMU block's camera (the master camera, "cam_0").
 * @return Matching set index, or `calib.modelSetCount()` when nothing matches.
 */
size_t selectModelSetForImu(const CalibrationData &calib, const CameraImuParams &imu,
                            const std::string &masterCameraId = "cam_0");

/**
 * @brief Adapt every camera of the device at its own streaming resolution and temperature, and
 *        refresh params_imu.yaml for the master camera in the same call.
 *
 * One call replaces the plumbing a caller would otherwise repeat: the master camera is always cam_0,
 * so the call finds ITS adapted parameters in the chosen parameter set, finds the mode whose
 * transform the re-output must apply, and re-outputs the file (@ref reoutputImuParams()). The caller
 * needs to know none of them - no camera id, no target mode, no transform, no block key.
 *
 * The steps, in order:
 *  1. @ref adaptAllCameras() adapts EVERY camera of @p config at its own runtime resolution and
 *     temperature; every alternative parameter set of @p calib is adapted the same way and comes
 *     back under its own block name, so the result is a drop-in @ref CalibrationData.
 *  2. The master camera is cam_0 - the first camera of @p config - by convention: params_imu.yaml is
 *     written by the calibration tool with the master camera as its camera block, and the block is
 *     always re-emitted as `cam0`. There is no key to detect and nothing to correct.
 *  3. The master camera's ADAPTED parameters are looked up inside the chosen set - @p modelSetIndex
 *     0 is @ref CalibrationData::cameras of the adapted result, 1.. is
 *     @ref CalibrationData::extra_model_sets()[@p modelSetIndex - 1] - and the re-output uses
 *     exactly those, so the IMU block matches the emitted params_cam.yaml. By default the set is
 *     NOT assumed to be 0: @ref selectModelSetForImu() reads the distortion model (and intrinsics)
 *     of the params_imu.yaml block, so a calibration whose sets use different lens models -
 *     `cameras` = KB, `cameras_ext1` = kb10 - refreshes the block from the set it actually came
 *     from. Pass an explicit index to override that.
 *  4. The re-output's @ref ImageTransform is the transform of the master camera's mode whose output
 *     size is that camera's requested runtime size (the caller's
 *     @ref CameraRuntimeState::width / @ref CameraRuntimeState::height for the id), the same
 *     by-size rule the rest of the library matches a mode to an adapted camera with (the FIRST such
 *     mode wins, exactly as in getCameraParams()/adaptAllCameras()).
 *  5. The caller's @p imu is never mutated: the re-output is written into
 *     @ref AdaptedDevice::imu, whose `imu0` block, gravity and distortion pass through unchanged.
 *
 * Nothing on the IMU side is an error: the selected set may not exist (an out-of-range
 * @p modelSetIndex degrades to set 0), the master camera may be missing from the chosen set (the
 * set's first camera is used instead), and a @p config without cameras has no adapted camera to
 * write at all (the parsed @p imu is handed back unchanged, with an empty
 * @ref AdaptedDevice::cameras).
 *
 * The orientation applied to T_cam_imu is the transform of the mode whose output size is the
 * written camera's requested runtime size (the FIRST match wins, like every other by-size lookup in
 * the library). When that lookup finds nothing - the written camera is one the caller supplied no
 * runtime state for, or its size is not one of its modes - the FIRST mode's transform is used, not
 * the identity; the identity applies only when the camera has no modes at all.
 *
 * @note The fallback only ever covers the IMU side of the call. @ref adaptAllCameras() keeps its
 *       own all-or-nothing contract: a camera of @p config that has no runtime-state entry, that
 *       the chosen calibration does not describe, or whose requested resolution is not one of its
 *       modes still fails the whole call - the library never invents a target resolution, and a
 *       half-adapted @ref AdaptedDevice::cameras would be worse than an error.
 *
 * @param config        convert.json configuration.
 * @param calib         Original calibration data (params_cam.yaml), all of its parameter sets.
 * @param imu           Parsed params_imu.yaml to refresh (never modified).
 * @param runtimeStates Per-camera runtime state: one entry per camera of @p config.
 * @param modelSetIndex Parameter set the refreshed block's parameters come from: @ref kModelSetAuto
 *        (default) = the set the params_imu.yaml block belongs to (@ref selectModelSetForImu, falling
 *        back to 0 when it cannot tell); 0 = the primary `cameras` block of the adapted result;
 *        1.. = its alternative sets. An index the result does not offer degrades to set 0.
 * @return The adapted camera parameters plus the refreshed params_imu.yaml (whose camera block is
 *         always emitted as `cam0`, since the master camera is cam_0).
 * @throws std::invalid_argument for exactly the reasons @ref adaptAllCameras() throws (a camera
 *         without a runtime-state entry, an unknown or duplicated id, a camera without modes, a
 *         requested resolution that is not one of that camera's modes, a camera the calibration set
 *         does not describe, a calibration window that cannot be anchored).
 */
AdaptedDevice adaptDevice(const ConvertConfig &config, const CalibrationData &calib,
                          const CameraImuParams &imu, const CameraRuntimeStateConfig &runtimeStates,
                          size_t modelSetIndex = kModelSetAuto);

}  // namespace camadapt
