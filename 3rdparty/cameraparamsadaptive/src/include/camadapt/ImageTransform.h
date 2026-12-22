// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file ImageTransform.h
 * @brief Image transform descriptor and mode/configuration structures for convert.json.
 */

#pragma once

#include "Types.h"

#include <cstring>
#include <string>
#include <vector>

namespace camadapt {

// Forward declaration: applyReadoutStates() only needs a reference to ConvertConfig.
struct ConvertConfig;

// ============================================================================
// Crop alignment
// ============================================================================

/**
 * @brief Bayer-grid alignment for crop rectangles.
 *
 * Colour sensors use a Bayer pattern, so a crop origin or size that is not a multiple of this
 * factor shifts the colour phase (e.g. RGGB -> GRBG) and corrupts the image. Cropping may happen
 * in the sensor or in the ISP, so the constraint applies unconditionally; a mono sensor only
 * loses at most one pixel of centring accuracy.
 *
 * Mirroring a crop (re-expressing its origin in the sensor's read-out frame) only preserves this
 * alignment when (sensor_size − crop_size) is a multiple of the factor too, so that rule is
 * enforced as well by validateConvertJson().
 */
constexpr int kCropAlignment = 2;

// ============================================================================
// Read-out orientation
// ============================================================================

/**
 * @brief Mirror/flip firmware applies to the sensor read-out so the image is upright.
 *
 * A module may be mounted upside down, and firmware then mirrors/flips the sensor read-out so
 * the picture comes out upright. Calibration is performed on that *corrected* image, so K_calib
 * already contains this correction and the SDK must NOT apply it a second time.
 *
 * How firmware obtains and programs the value is up to firmware; the library only consumes it.
 * The field is part of the config's semantic fingerprint, so recording it here makes the params
 * copy hold the ACTUAL state.
 */
struct ReadoutOrientation {
    ReadoutOrientation() : mirror(false), flip(false) {}
    ReadoutOrientation(bool mirrorValue, bool flipValue) : mirror(mirrorValue), flip(flipValue) {}

    bool mirror;  ///< Sensor read-out is mirrored horizontally (x → −x)
    bool flip;    ///< Sensor read-out is flipped vertically (y → −y)
};

// ============================================================================
// Read-out state handed in by firmware
// ============================================================================

/**
 * @brief One camera's actual read-out state, as configured by firmware.
 */
struct CameraReadoutState {
    std::string        camera_id;    ///< Must match CameraConfig::id
    ReadoutOrientation orientation;  ///< Actual mirror/flip of that camera
};

/**
 * @brief The complete set of read-out states firmware configured for a device.
 *
 * Firmware fills one entry per camera and hands the whole set to applyReadoutStates(). Matching
 * is by camera id, so entry order does not matter and calling it repeatedly is safe.
 */
struct ReadoutStateConfig {
    std::vector<CameraReadoutState> cameras;  ///< One entry per camera of the device

    /**
     * @brief Set (or replace) one camera's actual read-out state.
     * @param cameraId  Camera id as it appears in convert_config.json.
     * @param mirror    Actual horizontal mirror.
     * @param flip      Actual vertical flip.
     */
    void set(const std::string &cameraId, bool mirror, bool flip);
};

/**
 * @brief Write the firmware-configured read-out states into a config (in memory only).
 *
 * Firmware calls this once at startup, after configuring the sensor read-out and BEFORE the
 * fingerprint is computed, so everything downstream (fingerprint, params regeneration, crop
 * mapping) sees the actual state. Every camera of @p config must appear in @p actual: a missing
 * camera throws, an entry naming an unknown camera throws, and so does a duplicated id.
 * Assignment is absolute (never a toggle), so repeated calls are harmless, and only the
 * in-memory config is modified - convert_config.json on disk is never rewritten.
 *
 * @param config  Parsed config, updated in place.
 * @param actual  States configured by firmware.
 * @return Number of cameras whose value actually changed (0 when already in sync).
 * @throws std::invalid_argument when a camera of @p config is missing from @p actual, when an
 *         entry names an unknown camera, or when an id appears twice.
 */
size_t applyReadoutStates(ConvertConfig &config, const ReadoutStateConfig &actual);

// ============================================================================
// Sensor resolution handed in by firmware
// ============================================================================

/**
 * @brief One camera's actual sensor resolution, as enumerated by firmware.
 */
struct CameraSensorSize {
    std::string camera_id;    ///< Must match CameraConfig::id
    Size        sensor_size;  ///< Actual native resolution of that camera's sensor
};

/**
 * @brief The actual sensor resolution of every camera of a device.
 *
 * A module may mix cameras with **different** sensor resolutions (e.g. a 1920x1200 wide module
 * next to a 1600x1300 one), so the check cannot be a single device-wide size: it is per camera,
 * matched by id, exactly like @ref ReadoutStateConfig. The declared sensor_size in each camera's
 * config entry must equal its actual resolution; everything downstream (crop clamping,
 * calibration anchoring) is then driven by that camera's own sensor_size.
 */
struct SensorSizeConfig {
    std::vector<CameraSensorSize> cameras;  ///< One entry per camera of the device

    /**
     * @brief Set (or replace) one camera's actual sensor resolution.
     * @param cameraId  Camera id as it appears in convert_config.json.
     * @param width     Actual sensor width in pixels.
     * @param height    Actual sensor height in pixels.
     */
    void set(const std::string &cameraId, int width, int height);
};

// ============================================================================
// Module model handed in by firmware (multi-product identification)
// ============================================================================

/**
 * @brief One camera's actual module model (e.g. "rgb2610", "irm2405").
 */
struct CameraModuleId {
    std::string camera_id;  ///< Must match CameraConfig::id
    std::string module;     ///< Module model of that camera's module, lowercase
};

/**
 * @brief The module model of every camera of a device, as read from hardware.
 *
 * A single firmware image may serve several products that share a PID, so the PID alone is not
 * enough to pick the right convert_config.json: the per-camera module model is what distinguishes
 * them (e.g. two products on the same sensor but with different modules / lenses / FOV). Firmware
 * fills one entry per camera and hands the set to validateConfigIdentity().
 */
struct ModuleIdConfig {
    std::vector<CameraModuleId> cameras;  ///< One entry per camera of the device

    /**
     * @brief Set (or replace) one camera's module model.
     * @param cameraId  Camera id as it appears in convert_config.json.
     * @param module    Module model, lowercase (e.g. "rgb2615").
     */
    void set(const std::string &cameraId, const std::string &module);
};

// ============================================================================
// Image Transform Descriptor
// ============================================================================

/**
 * @brief Describes an image transform pipeline: Crop → Scale → Rotate → Mirror → Flip.
 */
struct ImageTransform {
    ImageTransform() : rotate(Rotation::DEG_0), mirror(false), flip(false), skipping(0), binning(0) {
        // crop/scale have no in-class initializer, so a default-constructed ImageTransform would
        // carry indeterminate values. Initialise them to the parser's own defaults for a mode
        // that omits the crop (all-zero = undefined crop, reported by validateConvertJson as
        // error 37/38) and to unity scale (1.0 = no magnification, see isUnityScale).
        crop.x      = 0;
        crop.y      = 0;
        crop.width  = 0;
        crop.height = 0;
        scale.x     = 1.0;
        scale.y     = 1.0;
        memset(reserved, 0, sizeof(reserved));
    }

    Rect     crop;             ///< Crop region in original image coordinates
    Vec2     scale;            ///< Scale factors (x, y)
    Rotation rotate;           ///< Rotation angle
    bool     mirror;           ///< Horizontal mirror (x → -x)
    bool     flip;             ///< Vertical flip (y → -y)
    int      skipping;         ///< Pixel skipping factor (0 = disabled, >1 = enabled)
    int      binning;          ///< Pixel binning factor (0 = disabled, >1 = enabled)
    int      reserved[16];     ///< Reserved for future extension
};

// ============================================================================
// Mode and Configuration (convert.json)
// ============================================================================

/**
 * @brief A single resolution mode configuration.
 *
 * lock controls adaptivity: lock=true keeps the configured values as-is; lock=false lets the
 * parameter tool recompute the crop from the calibration principal point (base modes) or inherit
 * it from a matching base mode (derived modes). Defaults to true.
 */
struct CameraMode {
    CameraMode() : lock(true) {
        memset(reserved, 0, sizeof(reserved));
    }

    std::string    name;           ///< Mode name (unique within a camera)
    std::string    description;    ///< Mode description
    Size           output_size;     ///< Output image resolution (width, height)
    ImageTransform transform;      ///< Image transform to achieve this mode
    bool           lock;           ///< Whether the mode participates in adaptation (default true)
    int            reserved[16];   ///< Reserved for future extension
};

/**
 * @brief Configuration for a single camera, containing all its modes.
 *
 * temp_coeff is the temperature compensation coefficient (px/°C) applied to the focal length at
 * runtime: F' = F + (runtimeTempC - calibTempC) * temp_coeff. 0.0 disables temperature
 * compensation (default).
 */
struct CameraConfig {
    CameraConfig() : id(), temp_coeff(0.0) {
        memset(reserved, 0, sizeof(reserved));
    }

    std::string              id;            ///< Camera ID (string, e.g. "cam_0")
    std::string              name;          ///< Camera name
    Size                     sensor_size;    ///< Sensor native resolution
    double                   temp_coeff;    ///< Temperature compensation coefficient (px/°C); 0 = disabled
    std::vector<CameraMode>  modes;         ///< Supported resolution modes
    ReadoutOrientation       readout_orientation;  ///< Read-out mirror/flip; filled by firmware
    std::string              module;        ///< Module model, lowercase (e.g. "rgb2610"); multi-product id
    int                      reserved[16];  ///< Reserved for future extension
};

// ============================================================================
// Camera↔IMU time-shift compatibility window (firmware timestamp migration)
// ============================================================================

/**
 * @brief Optional window that re-expresses an OLD camera's `timeshift_cam_imu` in the firmware's
 *        NEW timestamp scheme.
 *
 * Firmware used to stamp a frame at its **EoF** (end of read-out) and now stamps it at
 * **F-Sync** (frame sync, i.e. the start of the frame). The new stamp is EARLIER than the old one
 * by roughly the sensor's full-frame read-out time, so for the SAME physical device the two
 * schemes disagree by @ref readout_time — that is why every already-shipped camera reports a
 * `timeshift_cam_imu` that no longer matches a newly produced one, and motion compensation would
 * silently use a wrong offset per camera.
 *
 * The three fields travel together in convert_config.json (all three or none):
 *
 *   0.003   s   time_shift_value   expected timeshift of the NEW (F-Sync) scheme; window centre
 *   0.005   s   time_shift_range   window HALF width: the window is value ± range
 *   0.016   s   readout_time       full-frame read-out time (the EoF − F-Sync difference)
 *
 * A parsed `timeshift_cam_imu` INSIDE the window is already new-scheme and is left alone; one
 * OUTSIDE it is an old-scheme value and gets @ref readout_time added once, which lands it inside
 * the window — so the correction is **idempotent**: running it again (this library, then the SDK,
 * then a reboot) never shifts a value a second time. Both the library's re-output and the SDK's
 * own handling therefore converge on the same file.
 *
 * `present == false` (none of the three keys in convert_config.json) means "no migration": the
 * parsed params_imu.yaml travels through untouched, exactly as before this field existed. That
 * keeps every other product and every shipped convert_params.json byte-identical.
 */
struct ImuTimeShiftCompat {
    ImuTimeShiftCompat() : present(false), value(0.0), range(0.0), readout_time(0.0) {}

    bool   present;       ///< false = convert.json declared none of the three keys (legacy passthrough)
    double value;         ///< s, expected timeshift of the F-Sync scheme (window centre)
    double range;         ///< s, window HALF width (>= 0): the window is [value - range, value + range]
    double readout_time;  ///< s, full-frame read-out time added to an out-of-window (old-scheme) value

    /// Optional per-IMU-rate timing compensation (the firmware changed how the camera↔IMU time
    /// delay is measured). Declared in convert_config.json as `imu_freq` + `compensate_value`,
    /// two index-aligned arrays (Hz -> seconds). The value is ADDED to the migrated time shift
    /// only when exposure_center_aligned is true (Mid-Exposure); false (End-Exposure) leaves it
    /// unchanged. Both arrays are empty when the config declares no compensation at all.
    std::vector<int>    imu_freq;          ///< IMU output rates this product supports, e.g. {400, 1000}
    std::vector<double> compensate_value;  ///< s, added to the migrated timeshift, same order as imu_freq

    /// True when this config declares the per-rate compensation (`imu_freq` non-empty).
    bool hasCompensation() const { return !imu_freq.empty(); }
};

/**
 * @brief Complete convert.json configuration (all cameras).
 *
 * The same structure backs both files:
 *   - convert_config.json : file_type = "config" (hand-maintained; both fingerprints empty)
 *   - convert_params.json : file_type = "params" (written by generateParamsJson(); fingerprint
 *     hashes the source config's semantic fields, body_fingerprint this file's own)
 *
 * **Layout note.** Fields are appended in front of `reserved[16]`, so existing members keep their
 * offsets while `sizeof` grows. That is acceptable here because the firmware and the SDK both embed
 * this library as SOURCE (a consumer's library version therefore always equals its own), and the
 * SDK has not been released externally yet. Once the SDK ships and anyone links a PREBUILT
 * `camadapt.lib` (`cmake --install` + `find_package`), prefer putting new optional data in the
 * `reserved` pool with a magic+version header instead of adding a member: `ConvertConfig` is
 * returned BY VALUE and lives inside `std::vector<ConvertConfig>`, and C++ mangled symbols do not
 * record layout, so a header/library mismatch would corrupt memory instead of failing to link.
 */
struct ConvertConfig {
    ConvertConfig() : format_version(), file_type(), fingerprint(), description(), exposure_center_aligned(false) {
        memset(reserved, 0, sizeof(reserved));
    }

    std::string                format_version;    ///< Format version string
    std::string                file_type;         ///< File type: "config" or "params"
    std::string                fingerprint;       ///< Hash of the SOURCE config's semantic fields (params only)
    std::string                description;       ///< File description
    std::vector<CameraConfig>  cameras;           ///< All camera configurations
    std::string                body_fingerprint;  ///< Hash of THIS file's own semantic fields (params only)
    std::string                pid;               ///< Product PID, e.g. "0x1201"; selects this config (multi-product firmware)
    ImuTimeShiftCompat         time_shift_compat;  ///< Optional camera↔IMU time-shift window (absent = no migration)
    bool                       exposure_center_aligned;  ///< Device-wide: true = Mid-Exposure (compensate), false = End-Exposure. convert_config.json always false; convert_params.json carries the firmware-reported actual state
    int                        reserved[16];      ///< Reserved for future extension
};

// ============================================================================
// Format version support window
// ============================================================================

/// Format version this library writes (generateConvertJson / generateParamsJson).
constexpr const char *kFormatVersionCurrent = "2.5";

/// Oldest format version this library accepts. validateConvertJson() rejects anything outside
/// [kFormatVersionMin, kFormatVersionCurrent] with error code 63: below it the file predates the
/// readout_orientation and centred-sub-window calibration rules, and above
/// kFormatVersionCurrent it was written by a newer tool whose rules this build does not know
/// (unknown fields are ignored silently, so loading it could produce wrong parameters).
constexpr const char *kFormatVersionMin = "2.2";

// ============================================================================
// Crop ↔ read-out frame conversion
// ============================================================================

/**
 * @brief Re-express a crop region's origin in the sensor read-out frame.
 *
 * convert_params.json stores crop origins in the *calibration* frame: the image the calibration
 * saw, which the module's read-out mirror/flip had already made upright. Firmware crops the raw
 * read-out instead, so when it applies mirror/flip it must move the origin accordingly:
 *
 *   mirror + flip (180°):  x' = W − x − cw,  y' = H − y − ch
 *   mirror only:           x' = W − x − cw,  y' = y
 *   flip only:             x' = x,           y' = H − y − ch
 *
 * Only the origin moves - crop_width/crop_height are unchanged, so the same physical region keeps
 * its size. The result is aligned back onto the Bayer grid (kCropAlignment), so mirroring can
 * never hand firmware an off-grid origin; validateConvertJson() additionally requires
 * (sensor − crop) to be aligned, so this floor is normally a no-op. The mapping is its own inverse
 * only for origins already aligned to kCropAlignment: an off-grid origin is floored onto the grid
 * and does not come back to itself (e.g. 161 → 158 → 162).
 *
 * @param crop        Crop region as stored in convert_params.json (calibration frame).
 * @param sensorSize  Sensor native resolution.
 * @param readout     Read-out mirror/flip actually applied by firmware.
 * @return Crop region whose origin is expressed in the read-out frame.
 */
Rect mapCropToReadoutFrame(const Rect &crop, const Size &sensorSize, const ReadoutOrientation &readout);

}  // namespace camadapt