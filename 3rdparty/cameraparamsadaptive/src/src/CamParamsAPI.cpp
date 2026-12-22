// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file CamParamsAPI.cpp
 * @brief Implementation of the high-level convenience API.
 */

#include "camadapt/CamParamsAPI.h"

#include <cmath>
#include <sstream>
#include <stdexcept>

namespace camadapt {

// ============================================================================
// Internal helpers
// ============================================================================

namespace {

/// Locate a camera of the config by id. nullptr when absent: every caller words its own error
/// (the single-camera overload reports the id as "not found in convert.json").
const CameraConfig *findCameraById(const ConvertConfig &config, const std::string &cameraId) {
    for(const auto &cam : config.cameras) {
        if(cam.id == cameraId) {
            return &cam;
        }
    }
    return nullptr;
}

/// The FIRST mode of @p camera whose output size is exactly (width x height), or nullptr. This is
/// the documented "cam_id + width x height" mode lookup: the output resolution is unique within
/// one camera, so for any config accepted by validateConvertJson() the first match is THE match
/// (error 32 rejects a config that breaks that rule).
const CameraMode *findModeByOutputSize(const CameraConfig &camera, int width, int height) {
    for(const auto &m : camera.modes) {
        if(m.output_size.width == width && m.output_size.height == height) {
            return &m;
        }
    }
    return nullptr;
}

/// Resolve a mode by output size, or throw the error every all-or-nothing path of this file
/// produces ("Resolution WxH not found for camera ID ...").
const CameraMode &requireModeByOutputSize(const CameraConfig &camera, int width, int height) {
    const CameraMode *mode = findModeByOutputSize(camera, width, height);
    if(mode != nullptr) {
        return *mode;
    }
    std::ostringstream oss;
    oss << "Resolution " << width << "x" << height << " not found for camera ID " << camera.id;
    throw std::invalid_argument(oss.str());
}

/// Reject a config that lists the same camera id twice. Every by-id lookup in this file returns
/// the FIRST match, so a duplicated id would hand back two entries carrying the first camera's
/// data - and a mixed duplicate could even blame the wrong camera. validateConvertJson() already
/// rejects such a config (error 23), but adaptAllCameras() promises to fail loudly on its own.
void requireUniqueCameraIds(const ConvertConfig &config) {
    for(size_t i = 0; i < config.cameras.size(); ++i) {
        for(size_t j = 0; j < i; ++j) {
            if(config.cameras[j].id == config.cameras[i].id) {
                std::ostringstream oss;
                oss << "Camera ID " << config.cameras[i].id
                    << " appears twice in convert.json cameras (every camera must be listed exactly once)";
                throw std::invalid_argument(oss.str());
            }
        }
    }
}

/// Turn one ALREADY-RESOLVED (camera, mode) pair into that camera's parameters at the mode's own
/// transform: read the camera's calibration entry from @p sourceCameras (ONE parameter set of
/// @p calib), apply the temperature compensation on the native intrinsics, anchor the calibration
/// window into the sensor frame and run the resolution pipeline.
///
/// This is the single place the resolution pipeline is driven from, so the mode OBJECT (and
/// therefore its exact transform) is what reaches computeCameraParams(). Both public paths hand in
/// a mode they resolved from the caller's requested (width x height) - the single-camera overload
/// and adaptAllCameras() - and a camera carrying two modes of the same output size (rejected by
/// validateConvertJson() with error 32, but a hand-built config can still produce it) resolves to
/// the FIRST of them.
///
/// @p setName is the block the calibration entry comes from: empty for set 0 (`cameras`, the only
/// message a single-set file can produce) and the raw block key for an alternative set, so a camera
/// that a set does not describe is reported against that set instead of blaming the file.
CameraParams adaptCameraWithMode(const CameraConfig &camera, const CameraMode &mode,
                                 const std::vector<CameraParams> &sourceCameras,
                                 const std::string &setName, double runtimeTempC) {
    // Find original calibration data by camera ID
    const CameraParams *origParams = nullptr;
    for(const auto &cam : sourceCameras) {
        if(cam.camera_id == camera.id) {
            origParams = &cam;
            break;
        }
    }
    if(!origParams) {
        std::ostringstream oss;
        oss << "Camera ID " << camera.id << " not found in ";
        if(setName.empty()) {
            oss << "params.yaml";
        } else {
            oss << "model set '" << setName << "' of params.yaml";
        }
        throw std::invalid_argument(oss.str());
    }

    // Temperature compensation: adjust the calibration focal
    // length BEFORE the resolution pipeline so the compensation scales with the
    // mode's scale/skipping/binning factors. Disabled when runtimeTempC is NaN
    // (default) or temp_coeff == 0; when the camera has no calibration temperature
    // the compensation silently does not take effect (intrinsics unchanged, no
    // exception) - the library exposes no temperature status API.
    //
    // Everything else the set's own camera carries (name, extrinsics, vcm_code,
    // quoted_fields, calibration_temperature) is copied wholesale, so the emitted block keeps
    // the source's per-camera fidelity.
    CameraParams compensated = *origParams;
    compensated.intrinsics = compensateTemperature(origParams->intrinsics, origParams->calibration_temperature,
                                                   runtimeTempC, camera.temp_coeff);

    // Re-anchor the calibration to the full-sensor frame (centred sub-window calibration): the
    // calibration may have been done on a centred sub-window of the sensor, while
    // every crop in convert.json is expressed in sensor coordinates. No-op when the
    // calibration already used the full sensor.
    compensated = anchorCalibrationToSensor(compensated, camera.sensor_size);

    // Compute transformed parameters with THIS mode's transform.
    return computeCameraParams(compensated, mode.transform);
}

// ============================================================================
// Model sets: `cameras` (set 0) plus every `cameras<suffix>` block (sets 1..N)
// ============================================================================

/// One parameter set of a calibration file, in the shape the adaptation pipeline needs: its
/// cameras and the block name every error message and every emitted block uses (empty = set 0,
/// the primary `cameras` block).
struct ModelSetRef {
    ModelSetRef() : cameras(nullptr) {}

    const std::vector<CameraParams> *cameras;  ///< The set's cameras (never null once built)
    std::string                      name;     ///< Block key; empty for the primary set
};

/// The block name of model set @p index: "cameras" for 0, the stored key for an extra set, and
/// "cameras_ext<index>" for a set built in memory without a key (a parsed set always carries one).
std::string modelSetBlockName(const CalibrationData &calib, size_t index) {
    if(index == 0) {
        return "cameras";
    }
    const std::string &stored = calib.extra_model_sets[index - 1].name;
    if(!stored.empty()) {
        return stored;
    }
    std::ostringstream oss;
    oss << "cameras_ext" << index;
    return oss.str();
}

/// Reject a model-set index outside [0, modelSetCount()): the message names the index and how
/// many sets the calibration actually offers, so a caller can never silently read the wrong set.
void requireModelSetIndex(const CalibrationData &calib, size_t index) {
    const size_t count = 1 + calib.extra_model_sets.size();
    if(index < count) {
        return;
    }
    std::ostringstream oss;
    oss << "Model set index " << index << " is out of range (this calibration has " << count
        << " model set" << (count == 1 ? "" : "s") << ": 0 .. " << (count - 1) << ")";
    throw std::invalid_argument(oss.str());
}

/// Every parameter set of @p calib in file order: set 0 = `cameras`, then `extra_model_sets`.
std::vector<ModelSetRef> modelSetRefs(const CalibrationData &calib) {
    std::vector<ModelSetRef> refs;
    refs.reserve(1 + calib.extra_model_sets.size());
    ModelSetRef primary;
    primary.cameras = &calib.cameras;
    refs.push_back(primary);
    for(size_t i = 0; i < calib.extra_model_sets.size(); ++i) {
        ModelSetRef ref;
        ref.cameras = &calib.extra_model_sets[i].cameras;
        ref.name    = modelSetBlockName(calib, i + 1);
        refs.push_back(ref);
    }
    return refs;
}

/// Turn the per-set adapted camera vectors into the result CalibrationData: set 0 becomes
/// @ref CalibrationData::cameras and every extra set keeps its own block name, so
/// toYaml()/saveYamlFile() mirror the input with EVERY block adapted. The header comment is a
/// property of the calibration file and is carried over - and it is also what carries the
/// source's `calibration_info` block (kept verbatim inside it), so the adapted file keeps the
/// calibration record; every camera's name, extrinsics, vcm_code, quoted_fields and
/// calibration_temperature already travelled with the camera itself.
CalibrationData assembleModelSets(const CalibrationData &calib, const std::vector<ModelSetRef> &sets,
                                  std::vector<std::vector<CameraParams> > &perSet) {
    CalibrationData all;
    all.header_comment  = calib.header_comment;
    all.trailer_comment = calib.trailer_comment;
    if(perSet.empty()) {
        return all;  // no model set at all: nothing to adapt (never happens for a built set list)
    }
    all.cameras.swap(perSet[0]);
    all.extra_model_sets.reserve(sets.size() - 1);
    for(size_t s = 1; s < sets.size(); ++s) {
        CameraModelSet set;
        set.name = sets[s].name;
        set.cameras.swap(perSet[s]);
        all.extra_model_sets.push_back(set);
    }
    return all;
}

}  // namespace

// ============================================================================
// Public API
// ============================================================================

CameraParams getCameraParams(const ConvertConfig &config, const CalibrationData &calib, const std::string &cameraId, int width, int height, double runtimeTempC, size_t modelSetIndex) {
    // Find camera config by ID
    const CameraConfig *camConfig = findCameraById(config, cameraId);
    if(!camConfig) {
        std::ostringstream oss;
        oss << "Camera ID " << cameraId << " not found in convert.json";
        throw std::invalid_argument(oss.str());
    }

    // The parameter set this read is about: 0 (the default) is the primary `cameras` block, so a
    // default read keeps that block's behaviour and messages; any other index is validated
    // against the sets the calibration actually offers before anything is computed.
    requireModelSetIndex(calib, modelSetIndex);
    const std::vector<CameraParams> &sourceCameras = modelSetCameras(calib, modelSetIndex);
    const std::string                setName       = (modelSetIndex == 0) ? std::string() : modelSetBlockName(calib, modelSetIndex);

    // Find mode by output resolution, then resolve that camera's calibration, compensate the
    // runtime temperature, anchor the calibration window into the sensor frame and run the
    // resolution pipeline with that mode's transform. Index 0 reports the exact messages and
    // their order (unknown camera -> unknown resolution -> missing calibration) from this path;
    // the shared body lives in adaptCameraWithMode(), which adaptAllCameras() also drives with
    // the mode it resolved for that camera.
    return adaptCameraWithMode(*camConfig, requireModeByOutputSize(*camConfig, width, height),
                              sourceCameras, setName, runtimeTempC);
}

CalibrationData getCameraParams(const ConvertConfig &config, const CalibrationData &calib, int width, int height, double runtimeTempC) {
    // All-or-nothing one-resolution batch for a device whose cameras share one resolution. A
    // device whose cameras mix resolutions must NOT use it (see the header note): use
    // adaptAllCameras(), which takes each camera's own runtime resolution and always returns one
    // entry per camera of the config.
    //
    // EVERY parameter set of the calibration is adapted the same way (same per-camera pipeline:
    // temperature compensation -> calibration-window anchoring -> mode transform), each from its
    // OWN cameras, and comes back under its own block name - so saveYamlFile() mirrors an input
    // that carries `cameras` plus `cameras_ext1`, ... with every block adapted. Each camera of a
    // set is resolved against the mode the caller asked for exactly as set 0 is, so a camera that
    // is missing from the set (or from the config) fails the whole call.
    const std::vector<ModelSetRef>          sets = modelSetRefs(calib);
    std::vector<std::vector<CameraParams> > perSet(sets.size());
    for(const auto &cam : config.cameras) {
        const CameraMode &mode = requireModeByOutputSize(cam, width, height);
        for(size_t s = 0; s < sets.size(); ++s) {
            perSet[s].push_back(adaptCameraWithMode(cam, mode, *sets[s].cameras, sets[s].name, runtimeTempC));
        }
    }
    return assembleModelSets(calib, sets, perSet);
}

void CameraRuntimeStateConfig::set(const std::string &cameraId, int width, int height, double temperatureC) {
    // Replace IN PLACE when the id is already present: one entry per camera, never a duplicate
    // (a hand-built vector can still carry one - find() would then silently return the first).
    for(auto &entry : cameras) {
        if(entry.camera_id == cameraId) {
            entry.width         = width;
            entry.height        = height;
            entry.temperature_c = temperatureC;
            return;
        }
    }
    CameraRuntimeState entry;
    entry.camera_id     = cameraId;
    entry.width         = width;
    entry.height        = height;
    entry.temperature_c = temperatureC;
    cameras.push_back(entry);
}

const CameraRuntimeState *CameraRuntimeStateConfig::find(const std::string &cameraId) const {
    for(const auto &entry : cameras) {
        if(entry.camera_id == cameraId) {
            return &entry;
        }
    }
    return nullptr;
}

namespace {

/// Adapt one camera at the mode whose output size is exactly (width x height) into `out` - the
/// all-or-nothing path of adaptAllCameras(): a camera without that resolution throws the
/// single-camera overload's "Resolution WxH not found for camera ID ..." error instead of
/// silently falling back to another mode.
void appendAdaptedCameraAt(std::vector<CameraParams> &out, const CameraConfig &camera, int width, int height,
                           const std::vector<CameraParams> &sourceCameras, const std::string &setName,
                           double runtimeTempC) {
    out.push_back(adaptCameraWithMode(camera, requireModeByOutputSize(camera, width, height), sourceCameras,
                                      setName, runtimeTempC));
}

/// Reject a camera whose mode list is empty, naming the camera and the reason: no requested
/// resolution can be resolved for a camera that has no modes at all, and the library must never
/// invent one.
void requireModes(const CameraConfig &camera) {
    if(!camera.modes.empty()) {
        return;
    }
    std::ostringstream oss;
    oss << "Camera ID " << camera.id << " has no modes (no usable target resolution)";
    throw std::invalid_argument(oss.str());
}

/// Validate the caller's per-camera runtime-state table BEFORE adapting anything: an id that is
/// not in the config and the same id twice are caller mistakes worth naming (find() would
/// otherwise silently return the first entry of a duplicated id).
void requireKnownRuntimeStateIds(const ConvertConfig &config, const CameraRuntimeStateConfig &runtimeStates) {
    for(size_t i = 0; i < runtimeStates.cameras.size(); ++i) {
        const std::string &id    = runtimeStates.cameras[i].camera_id;
        bool               known = false;
        for(const auto &cam : config.cameras) {
            if(cam.id == id) {
                known = true;
                break;
            }
        }
        if(!known) {
            std::ostringstream oss;
            oss << "Camera ID " << id << " in the per-camera runtime states is not in convert.json";
            throw std::invalid_argument(oss.str());
        }
        for(size_t j = 0; j < i; ++j) {
            if(runtimeStates.cameras[j].camera_id == id) {
                std::ostringstream oss;
                oss << "Camera ID " << id << " appears twice in the per-camera runtime states";
                throw std::invalid_argument(oss.str());
            }
        }
    }
}

}  // namespace

CalibrationData adaptAllCameras(const ConvertConfig &config, const CalibrationData &calib,
                                const CameraRuntimeStateConfig &runtimeStates) {
    // A config that lists the same camera id twice would make the result carry the first
    // camera's data twice (every by-id lookup returns the first match): reject it up front.
    requireUniqueCameraIds(config);
    // The caller's table must be about THIS device: no unknown id, no duplicated id.
    requireKnownRuntimeStateIds(config, runtimeStates);

    // EVERY parameter set of the calibration is adapted - each from its OWN cameras, through the
    // same per-camera pipeline, at the SAME per-camera runtime state - and comes back under its
    // own block name, so saveYamlFile() mirrors an input carrying `cameras` plus `cameras_ext1`,
    // ... with every block adapted. A single-set calibration therefore still produces a single
    // `cameras` block.
    const std::vector<ModelSetRef>          sets = modelSetRefs(calib);
    std::vector<std::vector<CameraParams> > perSet(sets.size());
    for(const auto &cam : config.cameras) {
        // ONE entry per camera, or throw: there is no fallback target, because the library must
        // never choose a resolution - the streaming resolution is the caller's information.
        const CameraRuntimeState *state = runtimeStates.find(cam.id);
        if(state == nullptr) {
            std::ostringstream oss;
            oss << "Camera ID " << cam.id
                << " is missing from the per-camera runtime states (one entry per camera of the"
                   " config is required; the library never chooses a target resolution)";
            throw std::invalid_argument(oss.str());
        }
        requireModes(cam);
        // THIS camera's own requested (width x height) is resolved against THIS camera's modes and
        // adapted with THIS camera's own temperature - never a device-wide value.
        for(size_t s = 0; s < sets.size(); ++s) {
            appendAdaptedCameraAt(perSet[s], cam, state->width, state->height, *sets[s].cameras, sets[s].name,
                                  state->temperature_c);
        }
    }
    return assembleModelSets(calib, sets, perSet);
}

std::vector<Size> listSupportedResolutions(const ConvertConfig &config, const std::string &cameraId) {
    // Find camera config by ID
    const CameraConfig *camConfig = nullptr;
    for(const auto &cam : config.cameras) {
        if(cam.id == cameraId) {
            camConfig = &cam;
            break;
        }
    }
    if(!camConfig) {
        std::ostringstream oss;
        oss << "Camera ID " << cameraId << " not found in convert.json";
        throw std::invalid_argument(oss.str());
    }

    std::vector<Size> resolutions;
    for(const auto &mode : camConfig->modes) {
        resolutions.push_back(mode.output_size);
    }
    return resolutions;
}

std::vector<std::string> listCamerasSupportingResolution(const ConvertConfig &config, int width, int height) {
    // Pure query: a camera that does not offer the resolution is simply not listed, so a
    // device whose cameras expose different mode sets does not have to go through an exception
    // to find out which cameras it can ask for.
    std::vector<std::string> ids;
    for(const auto &cam : config.cameras) {
        for(const auto &mode : cam.modes) {
            if(mode.output_size.width == width && mode.output_size.height == height) {
                ids.push_back(cam.id);
                break;
            }
        }
    }
    return ids;
}

size_t modelSetCount(const CalibrationData &calib) {
    // Set 0 is always there (`cameras`, possibly empty for an empty file): a single-set file reports 1.
    return 1 + calib.extra_model_sets.size();
}

std::string modelSetName(const CalibrationData &calib, size_t index) {
    requireModelSetIndex(calib, index);
    return modelSetBlockName(calib, index);
}

const std::vector<CameraParams> &modelSetCameras(const CalibrationData &calib, size_t index) {
    requireModelSetIndex(calib, index);
    if(index == 0) {
        return calib.cameras;
    }
    return calib.extra_model_sets[index - 1].cameras;
}

std::vector<CameraModelInfo> modelSetCameraInfo(const CalibrationData &calib, size_t index) {
    // Pure display data: the ids (which is how every other API and the config match cameras) plus
    // the distortion model that distinguishes the sets from one another.
    const std::vector<CameraParams> &cameras = modelSetCameras(calib, index);
    std::vector<CameraModelInfo>     info;
    info.reserve(cameras.size());
    for(const auto &cam : cameras) {
        CameraModelInfo entry;
        entry.camera_id        = cam.camera_id;
        entry.distortion_model = cam.distortion.model;
        info.push_back(entry);
    }
    return info;
}

ValidateResult validateCameraModelSets(const CalibrationData &calib) {
    // Pure query over parsed data: it never throws, never writes and never changes the file, so a
    // malformed calibration is REPORTED here instead of being rejected (or silently mangled) by the
    // parser. Error codes: 71 = empty set, 72 = camera of set 0 missing from the set, 73 = camera
    // that only the set has.
    ValidateResult result;
    result.valid       = false;
    result.error_code  = 0;
    const std::string primaryName = "cameras";

    // An empty primary set is not "one set with no camera": nothing can be read from it at all.
    if(calib.cameras.empty()) {
        result.error_code    = 71;
        result.error_message = "model set '" + primaryName + "' is empty (every set must carry at least one camera)";
        return result;
    }

    for(size_t s = 0; s < calib.extra_model_sets.size(); ++s) {
        const std::string                setIndex = std::to_string(s + 1);
        const std::string                setName  = modelSetBlockName(calib, s + 1);
        const std::vector<CameraParams> &set      = calib.extra_model_sets[s].cameras;

        if(set.empty()) {
            result.error_code    = 71;
            result.error_message = "model set '" + setName + "' (index " + setIndex + ") is empty"
                                   " (it must carry the same " + std::to_string(calib.cameras.size())
                                   + " cameras as '" + primaryName + "')";
            return result;
        }

        // Every camera of set 0 must be described by this set ...
        for(const auto &cam : calib.cameras) {
            bool found = false;
            for(const auto &setCam : set) {
                if(setCam.camera_id == cam.camera_id) {
                    found = true;
                    break;
                }
            }
            if(!found) {
                result.error_code    = 72;
                result.error_message = "camera '" + cam.camera_id + "' of model set '" + primaryName
                                       + "' is missing from model set '" + setName + "' (index " + setIndex + ")";
                return result;
            }
        }
        // ... and this set must not add a camera set 0 does not have.
        for(const auto &setCam : set) {
            bool found = false;
            for(const auto &cam : calib.cameras) {
                if(cam.camera_id == setCam.camera_id) {
                    found = true;
                    break;
                }
            }
            if(!found) {
                result.error_code    = 73;
                result.error_message = "camera '" + setCam.camera_id + "' of model set '" + setName + "' (index "
                                       + setIndex + ") is not in model set '" + primaryName + "'";
                return result;
            }
        }
    }

    result.valid         = true;
    result.error_code    = 0;
    result.error_message = "every model set carries exactly the cameras of 'cameras'";
    return result;
}

std::string getAlgorithmVersion() {
    return "2.10.0";
}

}  // namespace camadapt