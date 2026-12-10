// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file Types.h
 * @brief Foundational geometric types, enums, and camera parameter structures.
 */

#pragma once

// memset() in the constructors below: the header must be self-contained, because firmware and
// SDK sources include it from arbitrary translation units (do not rely on <string> pulling it in).
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace camadapt {

// ============================================================================
// Basic Geometry Types
// ============================================================================

/**
 * @brief 2D integer size (width, height).
 */
struct Size {
    int width;
    int height;
};

/**
 * @brief 2D integer rectangle.
 */
struct Rect {
    int x;
    int y;
    int width;
    int height;
};

/**
 * @brief 2D double vector.
 */
struct Vec2 {
    double x;
    double y;
};

/**
 * @brief 3D double vector.
 */
struct Vec3 {
    double x;
    double y;
    double z;
};

/**
 * @brief 3x3 double matrix, row-major: m[row][col].
 */
struct Mat33 {
    double m[3][3];
};

// ============================================================================
// Rotation Enum
// ============================================================================

/**
 * @brief Rotation angle in degrees; the enumerator value is the physical angle, so the enum is
 *        read/written from JSON/YAML without any mapping.
 */
enum class Rotation : int {
    DEG_0   = 0,    ///< 0 degrees
    DEG_90  = 90,   ///< 90 degrees clockwise (image frame: x right, y down)
    DEG_180 = 180,  ///< 180 degrees
    DEG_270 = 270   ///< 270 degrees clockwise (image frame: x right, y down)
};

// ============================================================================
// Camera Parameter Sub-structures
// ============================================================================

/**
 * @brief Camera intrinsics (pinhole model).
 */
struct Intrinsics {
    double fx;  ///< Focal length x (pixels)
    double fy;  ///< Focal length y (pixels)
    double cx;  ///< Principal point x (pixels)
    double cy;  ///< Principal point y (pixels)
};

/**
 * @brief Camera distortion coefficients (Brown-Conrady radial/tangential model, extended with the
 *        optional rational terms k4..k6).
 */
struct Distortion {
    std::string model;  ///< Distortion model: "brown"
    double      k1;     ///< Radial distortion coefficient 1
    double      k2;     ///< Radial distortion coefficient 2
    double      k3;     ///< Radial distortion coefficient 3
    double      k4;     ///< Radial distortion coefficient 4 (rational)
    double      k5;     ///< Radial distortion coefficient 5 (rational)
    double      k6;     ///< Radial distortion coefficient 6 (rational)
    double      p1;     ///< Tangential distortion coefficient 1
    double      p2;     ///< Tangential distortion coefficient 2
};

/**
 * @brief Camera extrinsics (pose relative to reference camera).
 *
 * X_cam = rotation * X_world + translation
 */
struct Extrinsics {
    Mat33 rotation;     ///< 3x3 rotation matrix
    Vec3  translation;  ///< Translation vector [tx, ty, tz] in mm
};

// ============================================================================
// Complete Camera Parameters
// ============================================================================

/**
 * @brief ONE unmodeled field of a params_cam.yaml camera item, kept verbatim for re-output.
 *
 * The library models the documented camera fields and re-writes them from computed values; any
 * field it does NOT know (added by a newer calibration tool, e.g. `reproj_err_rmse`) is captured
 * here as the ORIGINAL SOURCE LINE, so it reaches the generated file unchanged and no library
 * update is needed when the calibration format grows a field. This is what keeps the "one library
 * for every product / firmware version" promise.
 */
struct ExtraYamlField {
    ExtraYamlField() : section(), text() {}

    std::string section;  ///< Where the field appeared: "" = the camera item itself, otherwise the modeled sub-block "intrinsics" / "distortion" / "extrinsics" (emitted inside that block)
    std::string text;     ///< The raw source line, exactly as written (including its leading indentation), without the line terminator; emitted verbatim
};

/**
 * @brief Complete camera parameters for a single camera at a given resolution.
 */
struct CameraParams {
    CameraParams()
        : camera_id(), camera_name(), image_size(), intrinsics(), distortion(), extrinsics(), vcm_code(0),
          calibration_temperature(std::numeric_limits<double>::quiet_NaN()), quoted_fields(), extra_fields() {
        memset(reserved, 0, sizeof(reserved));
    }

    std::string  camera_id;       ///< Camera ID (string, e.g. "cam_0")
    std::string  camera_name;     ///< Camera name
    Size         image_size;      ///< Image resolution (width, height)
    Intrinsics   intrinsics;      ///< Camera intrinsics
    Distortion   distortion;      ///< Distortion coefficients
    Extrinsics   extrinsics;      ///< Camera extrinsics
    int          vcm_code;        ///< VCM focus position (0 = infinity)
    double       calibration_temperature;  ///< Calibration temperature (°C) from params_cam.yaml environment.temperature; NaN when the file provides none
    std::vector<std::string> quoted_fields;  ///< Names of the string fields that were double-quoted in the source params_cam.yaml (`id`, `name`, `distortion_model`); the YAML writer re-emits exactly those in double quotes, so the generated file keeps the source's quoting. Empty for programmatically built data
    std::vector<ExtraYamlField> extra_fields;  ///< Unmodeled camera fields (and unmodeled fields inside `intrinsics` / `distortion` / `extrinsics`), kept verbatim in source order and re-emitted unchanged, so a newer calibration format needs no library change (e.g. `reproj_err_rmse` / `reproj_err_mean`). Empty for older-format files and for programmatically built data
    int          reserved[16];    ///< Reserved for future extension. reserved[0] carries the source's per-value number-notation mask (internal; do not use).
};

// ============================================================================
// Validation Result
// ============================================================================

/**
 * @brief Result of a validation operation.
 */
struct ValidateResult {
    ValidateResult() : valid(false), error_code(0), error_message() {}

    bool        valid;          ///< Whether validation passed
    int         error_code;     ///< Error code (0 = success)
    std::string error_message;  ///< Error description
};

/**
 * @brief One alternative parameter set of a calibration file: the same cameras as the primary
 *        set, each with its own intrinsics / extrinsics / distortion.
 *
 * A calibration file may offer several distortion models for the same cameras (for example the
 * primary `cameras:` block with model `KB` plus a `cameras_ext1:` block with model `kb10`).
 * @ref name is the block key exactly as the file writes it ("cameras_ext1"), so the set can be
 * written back under its own name.
 */
struct CameraModelSet {
    std::string               name;     ///< Block key exactly as written, e.g. "cameras_ext1"
    std::vector<CameraParams> cameras;  ///< Same camera ids as the primary set
};

// ============================================================================
// Calibration Data (params_cam.yaml)
// ============================================================================

/**
 * @brief Complete calibration data (corresponds to the camera section of params_cam.yaml).
 *
 * The source YAML may also carry file-level blocks that describe the calibration rather than a
 * camera: `calibration_info` (format version, calibration date, serial number, chart type, camera
 * count), `environment` (humidity, location, per-sensor calibration temperatures) and any block a
 * later version of the calibration tool adds. NONE of them is modeled - they never feed a
 * computation - but ALL of them are kept verbatim in @ref header_comment, so the YAML output
 * starts with them, byte for byte, followed by the camera sections.
 *
 * The one value read out of them is `environment.temperature`, which also reaches
 * @ref CameraParams::calibration_temperature (temperature compensation); that text is still the
 * source's record and is never rewritten.
 */
struct CalibrationData {
    CalibrationData() {
        memset(reserved, 0, sizeof(reserved));
    }

    std::vector<CameraParams>  cameras;  ///< Original resolution camera parameters (parameter set 0)
    std::string                header_comment;  ///< Every NON-camera byte of the source params_cam.yaml, verbatim (LF, no trailing newline): the leading comment block, `calibration_info`, `environment` and any other top-level block, in source order. Emitted verbatim above the camera sections, so the generated file keeps the source's header and calibration record instead of losing them. None of it is parsed (except `environment.temperature`, which is ALSO read into @ref CameraParams::calibration_temperature) and none of it feeds a computation; empty when the source has no such content. A file-level block the source wrote AFTER the cameras goes to @ref trailer_comment instead, so its position is kept
    std::string                trailer_comment;  ///< Every NON-camera byte the source wrote AFTER the last camera block (e.g. the `stereo_pairs` bundle of a newer calibration), verbatim (LF, no trailing newline). Emitted verbatim after the camera blocks, so its POSITION is preserved too - the header bucket above only holds what precedes the cameras. Empty for older-format files
    std::vector<CameraModelSet> extra_model_sets;  ///< Alternative parameter sets of the same cameras (sets 1..N; set 0 is @ref cameras), in the order the file writes them; empty for a file with a single `cameras:` block
    int                        reserved[16];  ///< Reserved for future extension
};

// ============================================================================
// params_imu.yaml (camera + IMU)
// ============================================================================

/**
 * @brief Camera+IMU calibration data (corresponds to params_imu.yaml).
 *
 * Only the camera side (the MASTER camera's intrinsics, resolution, distortion, T_cam_imu) is
 * modeled and re-output by the SDK when the master camera resolution or orientation changes; the
 * imu0 block is passthrough data that is never transformed. T_cam_imu is the 4x4 homogeneous
 * transform, expressed here through @ref Extrinsics (rotation 3x3 + translation 3).
 *
 * THE MASTER CAMERA IS ALWAYS `cam_0`, and the file's camera block is always emitted as `cam0:`.
 * That is a fixed convention, not something the library resolves: params_imu.yaml is written by the
 * calibration tool with the master camera first, so there is no key to detect or correct.
 */
struct CameraImuParams {
    /// Every member is value-initialized: a params_imu.yaml without a recognizable camera block
    /// yields deterministic zeros, never indeterminate memory.
    CameraImuParams()
        : intrinsics(), resolution(), distortion_model(), distortion_coeffs(), timeshift_cam_imu(0.0),
          T_cam_imu(), cam0_order(), imu0_text(), gravity(), extra_blocks(), block_order() {
        memset(reserved, 0, sizeof(reserved));
    }

    Intrinsics                intrinsics;          ///< cam0 intrinsics
    Size                     resolution;          ///< cam0 resolution [width, height]
    std::string              distortion_model;    ///< Distortion model (e.g. "KB")
    std::vector<double>      distortion_coeffs;  ///< Distortion coefficients (KB: [k1..k4])
    double                  timeshift_cam_imu;   ///< Time shift between camera and IMU
    Extrinsics              T_cam_imu;          ///< Transform from IMU frame to camera frame
    std::vector<std::string> cam0_order;         ///< cam0 field emission order: known-key tokens ("T_cam_imu", "timeshift_cam_imu", "intrinsics", "distortion_model", "distortion_coeffs", "resolution") or raw "key: value" lines for non-modeled fields; preserves the source order on re-output
    std::string              imu0_text;          ///< Raw passthrough imu0 block (never transformed)
    std::vector<double>      gravity;            ///< Gravity vector [gx, gy, gz] in the **unified world frame (calibration-board plane 0)**, m/s^2 - NOT the IMU frame
    std::string              extra_blocks;       ///< Unmodeled TOP-LEVEL blocks of params_imu.yaml (a `key:` header plus its indented body), kept verbatim. The OpenCV flavour lines (`%YAML:1.0`, `---`), comments outside a block and storage-pad lines are NOT collected, so existing files keep their byte output
    std::vector<std::string> block_order;        ///< TOP-LEVEL block order of the source params_imu.yaml: modeled tokens `cam0` / `imu0` / `gravity` or an unmodeled block key (`calibration_info`, `mag0`, ...). Empty for programmatically-built data, which then uses the legacy cam0/imu0/gravity/extra order.
    int                      reserved[16];       ///< Reserved for future extension. reserved[0] carries the source's per-value number-notation mask (internal; do not use).
};

// ============================================================================
// IMU Intrinsics (the imu0 block of params_imu.yaml)
// ============================================================================

/**
 * @brief Accelerometer intrinsics.
 *
 * Mirrors the released SDK accelerometer struct field-for-field: copy field by field, never
 * memcpy (the SDK struct may carry extra fields or a different packing). The 9-element matrices
 * are 3x3 in **row-major** order: `m[r * 3 + c]` is row @c r, column @c c.
 *
 * Correction model: `AccCalib = M_acc * AccRaw - AccBias`, with @ref scale_misalignment the
 * file's `M_acc`, flattened row-major and used **as-is** (no transpose, no inverse).
 * @ref gravity is in the **unified world frame (calibration-board plane 0)**, in m/s^2 - NOT
 * the IMU frame.
 */
struct AccelIntrinsics {
    double noise_density;      ///< Noise density
    double random_walk;        ///< Random walk
    double reference_temp;     ///< Reference temperature (degC) the intrinsics were calibrated at
    double bias[3];            ///< Accelerometer bias (file key `AccBias`)
    double gravity[3];         ///< Gravity vector [gx, gy, gz] in the **unified world frame (calibration-board plane 0)**, m/s^2 - NOT the IMU frame
    double scale_misalignment[9];  ///< 3x3 scale/misalignment matrix, row-major (file key `M_acc`, used as-is)
    double temp_slope[9];      ///< 3x3 temperature slope, row-major (file key `imu0.accelerometer.temp_slope`; absent in the current files -> all zeros)
};

/**
 * @brief Gyroscope intrinsics.
 *
 * Mirrors the released SDK gyroscope struct field-for-field - **no `gravity`** (gravity is an
 * accelerometer quantity, and it lives in the unified world frame, not the IMU frame). The
 * 9-element matrices are 3x3 in **row-major** order: `m[r * 3 + c]` is row @c r, column @c c.
 *
 * Correction model: `GyrCalib = M_gyr * (C_gyro_i * GyrRaw) - GyroBias`, so @ref
 * scale_misalignment is the flattened row-major **matrix product** `M_gyr * C_gyro_i` (in that
 * order), not simply `M_gyr`.
 */
struct GyroIntrinsics {
    double noise_density;      ///< Noise density
    double random_walk;        ///< Random walk
    double reference_temp;     ///< Reference temperature (degC) the intrinsics were calibrated at
    double bias[3];            ///< Gyroscope bias (file key `GyrBias`)
    double scale_misalignment[9];  ///< 3x3 scale/misalignment matrix, row-major = `M_gyr * C_gyro_i`
    double temp_slope[9];      ///< 3x3 temperature slope, row-major (file key `imu0.gyroscope.temp_slope`; absent in the current files -> all zeros)
};

/**
 * @brief Magnetometer intrinsics.
 *
 * Mirrors the released SDK magnetometer struct, whose field set differs from the
 * accelerometer/gyroscope ones: no noise density, random walk, bias or gravity; instead a
 * misalignment matrix, a soft-iron matrix, a per-axis scale and a hard-iron offset. The
 * 9-element matrices are 3x3 in **row-major** order.
 *
 * No magnetometer section exists in params_imu.yaml yet, so every field here stays zero and
 * @ref ImuIntrinsics::has_mag is false. Adding one later changes no `format_version`, no
 * fingerprint and no existing struct layout, but it does require a library release with a new
 * parse branch.
 */
struct MagIntrinsics {
    double reference_temp;     ///< Reference temperature (degC) the intrinsics were calibrated at
    double temp_slope[9];      ///< 3x3 temperature slope, row-major
    double misalignment[9];    ///< 3x3 misalignment matrix, row-major
    double soft_iron[9];       ///< 3x3 soft-iron matrix, row-major
    double scale[3];           ///< Per-axis scale
    double hard_iron[3];       ///< Hard-iron offset
};

/**
 * @brief The IMU's own intrinsics, parsed out of the `imu0` block of params_imu.yaml.
 *
 * Produced by @ref parseImuIntrinsics(). This is a purely **additive** read-only view:
 * @ref CameraImuParams keeps the `imu0` block as verbatim passthrough text (`imu0_text`), the
 * file format and `format_version` are unchanged, and IMU intrinsics never participate in any
 * fingerprint - so a firmware does not have to be rebuilt to gain this data.
 *
 * @ref has_mag distinguishes "this file has no magnetometer" (false, all of @ref mag zero) from
 * "the magnetometer is present but reads all zeros" (true).
 */
struct ImuIntrinsics {
    AccelIntrinsics accel;  ///< Accelerometer intrinsics (bias + `M_acc` + top-level gravity)
    GyroIntrinsics  gyro;   ///< Gyroscope intrinsics (bias + `M_gyr * C_gyro_i`)
    MagIntrinsics   mag;    ///< Magnetometer slot - all zeros until a magnetometer section appears in the file
    bool            has_mag;  ///< Whether the magnetometer slot is populated (currently always false)
};

}  // namespace camadapt