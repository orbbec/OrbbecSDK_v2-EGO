// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file YamlParser.hpp
 * @brief Internal minimal YAML parsers for params_cam.yaml / params_imu.yaml.
 *
 * These are line-by-line state machine parsers that handle the specific calibration
 * file formats. They are NOT general-purpose YAML parsers.
 */

#pragma once

#include "camadapt/Types.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace camadapt {
namespace internal {

// ============================================================================
// Shared helpers
// ============================================================================

inline std::vector<bool> yamlScientificTokens(const std::string &text) {
    std::vector<bool> result;
    const char       *p = text.c_str();
    while(*p != '\0') {
        char *end = nullptr;
        std::strtod(p, &end);
        if(end == p) {
            ++p;
            continue;
        }
        std::string token(p, static_cast<size_t>(end - p));
        result.push_back(token.find('e') != std::string::npos || token.find('E') != std::string::npos);
        p = end;
    }
    return result;
}

inline bool yamlIsComment(const std::string &line) {
    size_t pos = line.find_first_not_of(" \t");
    return (pos != std::string::npos && line[pos] == '#');
}

inline std::string yamlStrip(const std::string &s) {
    size_t start = s.find_first_not_of(" \t");
    if(start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t");
    return s.substr(start, end - start + 1);
}

inline std::string yamlStripQuotes(const std::string &s) {
    if(s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        return s.substr(1, s.size() - 2);
    }
    return s;
}

/// True when the source wrote the scalar in double quotes (`name: "IR_L"`). The stripped raw
/// token is inspected, so the quote information survives even though the parsed value does not
/// carry it (writeYamlScalar() re-emits exactly the source-quoted fields quoted).
inline bool yamlIsDoubleQuoted(const std::string &s) {
    return s.size() >= 2 && s.front() == '"' && s.back() == '"';
}

inline bool yamlIsSequenceItem(const std::string &stripped) {
    return stripped.size() >= 2 && stripped[0] == '-' && stripped[1] == ' ';
}

/// Indentation of a raw line: the number of leading spaces / tabs. Used to tell a top-level
/// section key (column 0) from a key nested inside a section.
inline size_t yamlIndent(const std::string &line) {
    size_t i = 0;
    while(i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
        ++i;
    }
    return i;
}

/// True for the primary camera block `cameras` and for every alternative parameter set whose key
/// is `cameras` + a non-empty suffix (`cameras_ext1`, `cameras_ext2`, any future `cameras_...`).
inline bool yamlIsCameraSetKey(const std::string &key) {
    return key.compare(0, 7, "cameras") == 0;
}

/**
 * @brief Parse an inline sequence like [1.0, 0.0, 0.0] into doubles.
 */
inline std::vector<double> yamlParseInlineSequence(const std::string &s) {
    std::vector<double> result;
    std::string       inner = s;
    if(!inner.empty() && inner.front() == '[') inner.erase(0, 1);
    if(!inner.empty() && inner.back() == ']') inner.pop_back();

    std::istringstream ss(inner);
    std::string        token;
    while(std::getline(ss, token, ',')) {
        token = yamlStrip(token);
        if(!token.empty()) {
            result.push_back(std::stod(token));
        }
    }
    return result;
}

// ============================================================================
// params_cam.yaml Parser State Machine
// ============================================================================

enum class CamYamlState {
    TOP,
    IN_CALIBRATION_INFO,   // skipped (calibration record, not modeled)
    IN_ENVIRONMENT,        // skipped (calibration record, not modeled)
    IN_ENVIRONMENT_TEMPERATURE,  // environment.temperature: per-camera calibration temperature
    IN_CAMERAS,
    IN_CAMERA,
    IN_CAMERA_INTRINSICS,
    IN_CAMERA_DISTORTION,
    IN_CAMERA_EXTRINSICS,
    IN_EXTRINSICS_ROTATION,
};

/**
 * @brief Minimal line-by-line parser for params_cam.yaml.
 *
 * The camera sections are modeled. Everything else in the file (comment header, `calibration_info`,
 * `environment`, any other top-level block) is not modeled but is kept verbatim as part of
 * CalibrationData::header_comment (captureHeaderComment()), so the generated file carries it
 * unchanged; the only value read out of it is environment.temperature, whose per-camera
 * calibration temperature (sensor id → value_t) is stored on CameraParams.
 *
 * The camera section may be written as more than one block: `cameras` is parameter set 0 and a
 * key of the form `cameras` + suffix (`cameras_ext1`, ...) is an ALTERNATIVE complete parameter
 * set for the same camera ids (e.g. a second distortion model). Every block keeps its own camera
 * context (activeBlockKey_ / activeSetIndex_), so a key of one block can never write into the
 * camera of another block or of the primary set.
 *
 * Parsing stays liberal - a block of an unexpected shape (not a sequence, or items without an
 * id) and any unrecognised top-level key are skipped rather than rejected; validation is a
 * separate step.
 */
class YamlParser {
public:
    YamlParser()
        : state_(CamYamlState::TOP), currentCamera_(nullptr), rotationRow_(0), activeSetIndex_(-1),
          extraIndent_(-1), currentIndent_(0) {}

    CalibrationData parse(const std::string &content) {
        captureHeaderComment(content);

        std::istringstream stream(content);
        std::string        line;
        int                lineNum = 0;

        while(std::getline(stream, line)) {
            lineNum++;

            // Strip trailing \r
            if(!line.empty() && line.back() == '\r') {
                line.pop_back();
            }

            // An unmodeled field may open a nested block (e.g. a future `reprojection:` map): every
            // deeper line belongs to it and is kept verbatim. A line at the same or a shallower
            // indent ends the block and is dispatched normally.
            if(extraIndent_ >= 0) {
                const std::string strippedExtra = yamlStrip(line);
                if(!strippedExtra.empty() && yamlIndent(line) > static_cast<size_t>(extraIndent_)) {
                    if(currentCamera_ != nullptr) {
                        ExtraYamlField extra;
                        extra.section = extraSection_;
                        extra.text    = line;
                        currentCamera_->extra_fields.push_back(extra);
                    }
                    continue;
                }
                extraIndent_ = -1;
                extraSection_.clear();
            }

            // Skip empty lines and comments
            if(line.empty() || yamlIsComment(line)) {
                continue;
            }

            try {
                parseLine(line);
            } catch(const std::exception &e) {
                throw std::runtime_error("Line " + std::to_string(lineNum) + ": " + e.what());
            }
        }

        // The environment.temperature block precedes the cameras section, so the
        // per-camera calibration temperature is applied after all cameras are parsed. One file is
        // one calibration, so an alternative parameter set of the same cameras shares it.
        for(auto &cam : data_.cameras) {
            applyCalibrationTemperature(cam);
        }
        for(auto &set : data_.extra_model_sets) {
            for(auto &cam : set.cameras) {
                applyCalibrationTemperature(cam);
            }
        }

        return data_;
    }

private:
    CalibrationData           data_;
    CamYamlState              state_;
    CameraParams *            currentCamera_;
    int                       rotationRow_;
    std::string               activeBlockKey_;    ///< Raw key of the camera block being parsed ("" = none)
    int                       activeSetIndex_;    ///< Index into extra_model_sets, or -1 for set 0 / no set
    std::map<std::string, double> calibTemps_;      ///< environment.temperature: sensor id → °C
    std::string               currentTempSensor_;   ///< sensor id of the temperature item being parsed
    int                       extraIndent_;         ///< indent of the unmodeled field whose nested lines are being kept (-1 = none)
    std::string               extraSection_;        ///< section that field belongs to ("" = camera item level)
    size_t                    currentIndent_;       ///< indentation of the line currently being dispatched
    std::string               currentRawLine_;      ///< the line currently being dispatched (kept verbatim for unmodeled fields)

    /// Per-camera calibration temperature of the environment.temperature block; a camera
    /// the file does not list keeps NaN (= its temperature compensation stays off).
    void applyCalibrationTemperature(CameraParams &cam) const {
        auto it = calibTemps_.find(cam.camera_id);
        cam.calibration_temperature =
            (it != calibTemps_.end()) ? it->second : std::numeric_limits<double>::quiet_NaN();
    }

    /// Close the block being parsed: no camera and no model set stays current, so nothing that
    /// follows can write into the previous block's camera.
    void endBlock() {
        currentCamera_ = nullptr;
        activeBlockKey_.clear();
        activeSetIndex_ = -1;
        rotationRow_    = 0;
    }

    /// True while the parser is inside one camera of the active block.
    bool inCameraState() const {
        return state_ == CamYamlState::IN_CAMERA || state_ == CamYamlState::IN_CAMERA_INTRINSICS
               || state_ == CamYamlState::IN_CAMERA_DISTORTION || state_ == CamYamlState::IN_CAMERA_EXTRINSICS
               || state_ == CamYamlState::IN_EXTRINSICS_ROTATION;
    }

    /// The camera vector of the active block: `data_.cameras` for set 0 (`cameras`) and the set's
    /// own vector for `cameras` + suffix.
    std::vector<CameraParams> &activeCameras() {
        if(activeSetIndex_ >= 0) {
            return data_.extra_model_sets[static_cast<size_t>(activeSetIndex_)].cameras;
        }
        return data_.cameras;
    }

    /// Give the active block its own entry the first time one of its cameras starts: set 0 is
    /// `data_.cameras` (always there), a `cameras` + suffix block gets a CameraModelSet carrying
    /// its raw key. A block that never starts a camera never creates an entry.
    void commitActiveSet() {
        if(activeSetIndex_ >= 0 || activeBlockKey_.empty() || activeBlockKey_ == "cameras") {
            return;
        }
        CameraModelSet set;
        set.name = activeBlockKey_;
        data_.extra_model_sets.push_back(set);
        activeSetIndex_ = static_cast<int>(data_.extra_model_sets.size()) - 1;
    }

    /// A top-level line that cannot belong to any file-level block of this format.
    ///
    /// The document root of a params_cam file is a MAPPING (`calibration_info:`, `environment:`,
    /// `cameras:` ...), so a top-level bare scalar in it is not valid YAML: it can only be storage
    /// padding or corruption. The concrete case is the device-side "odd byte count -> even" pad: a
    /// firmware that pads an odd-sized params_cam.yaml by appending one byte puts a printable
    /// character there (e.g. `'1'`), and keeping that line would hoist it above the cameras and make
    /// output_params_cam.yaml unparsable - the customer-reported "an extra 1 appeared in the
    /// output" defect.
    ///
    /// Dropped lines are top-level scalars only: blank lines, `#` comments, sequence items (`- `)
    /// that continue a block, mapping keys (`key:`) and the YAML document markers stay untouched,
    /// so every well-formed file is still captured byte-for-byte.
    static bool isStoragePadLine(const std::string &line) {
        const std::string stripped = yamlStrip(line);
        if(stripped.empty() || stripped[0] == '#') {
            return false;
        }
        if(yamlIsSequenceItem(stripped) || yamlIndent(line) != 0) {
            return false;
        }
        if(stripped == "---" || stripped == "...") {
            return false;
        }
        if(stripped[0] == ':') {
            return true;  // a lone `:` (or `: value`) has no key: padding, not a block
        }
        return stripped.find(':') == std::string::npos;
    }

    /**
     * @brief Keep every NON-camera byte of the file verbatim, for re-output.
     *
     * Stored in CalibrationData::header_comment, which the writer emits above the camera blocks:
     * the leading comment block, `calibration_info`, `environment`, and any other top-level block
     * the library does not model - present or future - are all captured as TEXT, in source order,
     * with key names, values, quote styles, inner comments and blank lines untouched.
     *
     * The rule is "everything that is not part of a camera block": a top-level line whose key is
     * `cameras` + suffix opens a camera block (the same yamlIsCameraSetKey() rule the state machine
     * uses), and every line while that block lasts is skipped. A top-level line that is a
     * `- ` sequence item continues the enclosing block (YAML allows a block sequence at its key's
     * own indentation), so it never starts a camera block by accident.
     *
     * The purpose is information preservation, not decoration: `calibration_info` (calibration
     * record), `environment` (humidity / location / per-sensor calibration temperatures) and any
     * field the calibration tool adds later must reach output_params_cam.yaml unchanged, and a
     * field the tool adds must need no library change. None of it is modeled or parsed into the
     * computed parameters - except `environment.temperature`, which is ALSO read into
     * CameraParams::calibration_temperature for temperature compensation; the text itself is the
     * source's record and is never rewritten.
     *
     * Why a pre-scan instead of the state machine: the main loop drops blank lines and comments
     * before parseLine() ever sees them, so only a pre-scan can keep this content byte-exact. It
     * also keeps the round trip idempotent - a generated file carries the same prefix, so
     * re-parsing and re-writing it reproduces the same bytes instead of losing the content on the
     * second pass.
     *
     * Note the one positional consequence: a non-camera block that the source wrote AFTER a camera
     * block is hoisted above the cameras on output (one blank line separates it from the next
     * hoisted block). Top-level YAML mappings are order-independent, so no data changes - and the
     * shipped files put all of it before `cameras:` anyway, which keeps their bytes as they were.
     */
    void captureHeaderComment(const std::string &content) {
        const std::vector<std::string> lines = splitLines(content);

        // Two buckets, so a block keeps its POSITION relative to the cameras:
        //   header  - every non-camera line before the FIRST camera block (comment header,
        //             `calibration_info`, `environment`, ...), emitted above the cameras;
        //   trailer - every non-camera line after the LAST camera block (e.g. the `stereo_pairs`
        //             bundle a newer calibration tool appends), emitted after the cameras.
        // A non-camera block written BETWEEN two camera blocks goes to the trailer (it can only be
        // placed after the cameras then; top-level mappings are order-independent).
        std::vector<std::string> header;
        std::vector<std::string> trailer;
        bool                     seenCameraBlock    = false;
        bool                     insideCameraBlock  = false;
        bool                     skippedCameraBlock = false;

        for(size_t i = 0; i < lines.size(); ++i) {
            const std::string &line     = lines[i];
            const std::string  stripped = yamlStrip(line);
            const bool         blank    = stripped.empty();
            const bool         comment  = !blank && stripped[0] == '#';
            const bool         seqItem  = yamlIsSequenceItem(stripped);

            // Only a top-level key line can open or close a block; a `- ` item belongs to the
            // block it is in (also when written at the key's own indentation).
            if(!blank && !comment && !seqItem && yamlIndent(line) == 0) {
                insideCameraBlock = isCameraBlockLine(line);
                if(insideCameraBlock) {
                    seenCameraBlock = true;
                }
            }

            if(insideCameraBlock) {
                skippedCameraBlock = true;  // camera blocks are re-generated by the writer
                continue;
            }
            // Storage padding / corrupt top-level scalar (`1`, `g`, `gt`, a lone `:`): dropped,
            // never written back into the generated file.
            if(isStoragePadLine(line)) {
                continue;
            }
            if(skippedCameraBlock) {
                std::vector<std::string> &bucket = seenCameraBlock ? trailer : header;
                if(!bucket.empty()) {
                    bucket.push_back("");  // a block after the cameras keeps one blank line
                }
                skippedCameraBlock = false;
            }
            (seenCameraBlock ? trailer : header).push_back(line);
        }

        data_.header_comment  = joinLines(trimBlankTail(header));
        data_.trailer_comment = joinLines(trimBlankTail(trailer));
    }

    /// Drop trailing blank lines: the writer adds the separator itself.
    static std::vector<std::string> trimBlankTail(std::vector<std::string> lines) {
        while(!lines.empty() && yamlStrip(lines.back()).empty()) {
            lines.pop_back();
        }
        return lines;
    }

    /// Join LF-normalized lines back into text (no trailing newline).
    static std::string joinLines(const std::vector<std::string> &lines) {
        std::string out;
        for(size_t k = 0; k < lines.size(); ++k) {
            if(k > 0) {
                out += '\n';
            }
            out += lines[k];
        }
        return out;
    }

    /// Split @p content into LF-normalized lines (`\r` stripped), the way every parser here reads it.
    static std::vector<std::string> splitLines(const std::string &content) {
        std::vector<std::string> lines;
        std::istringstream       stream(content);
        std::string              line;
        while(std::getline(stream, line)) {
            if(!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            lines.push_back(line);
        }
        return lines;
    }

    /// True for a top-level line that opens a camera block: a key starting with `cameras`
    /// (`cameras`, `cameras_ext1`, ...) - the same rule the state machine applies.
    static bool isCameraBlockLine(const std::string &line) {
        const std::string stripped = yamlStrip(line);
        const size_t      colonPos = stripped.find(':');
        if(colonPos == std::string::npos) {
            return false;
        }
        return yamlIsCameraSetKey(yamlStrip(stripped.substr(0, colonPos)));
    }

    /// Remember that the source wrote this string field in double quotes, so writeCameraParams()
    /// can re-emit it quoted (per-field quote fidelity). Any string field that goes through the
    /// parser can be recorded the same way, without touching the writer's field list.
    void markSourceQuoted(const std::string &key, const std::string &rawValue) {
        if(!currentCamera_ || !yamlIsDoubleQuoted(rawValue)) {
            return;
        }
        std::vector<std::string> &fields = currentCamera_->quoted_fields;
        if(std::find(fields.begin(), fields.end(), key) == fields.end()) {
            fields.push_back(key);
        }
    }

    void parseLine(const std::string &line) {
        std::string  stripped = yamlStrip(line);
        const size_t indent   = yamlIndent(line);
        currentRawLine_       = line;
        currentIndent_        = indent;

        if(yamlIsSequenceItem(stripped)) {
            parseSequenceItem(stripped);
            return;
        }

        size_t colonPos = stripped.find(':');
        if(colonPos == std::string::npos) {
            return;  // Skip lines without colon
        }

        std::string key = yamlStrip(stripped.substr(0, colonPos));
        std::string value;
        if(colonPos + 1 < stripped.size()) {
            value = yamlStrip(stripped.substr(colonPos + 1));
        }

        handleKeyValue(key, value, indent);
    }

    /**
     * @brief Route one `key: value` line through the params_cam.yaml state machine.
     *
     * A key at column 0 is a top-level section key. The recognised ones open their section; any
     * other one ENDS the block being parsed (state TOP) instead of being read as a continuation
     * of `cameras` - which would otherwise turn an unknown block's `- id: ...` items into extra
     * cameras with duplicated ids, and its `intrinsics:` / `distortion:` keys into writes to the
     * previous camera.
     */
    void handleKeyValue(const std::string &key, const std::string &value, size_t indent) {
        // Top-level section keys
        if(indent == 0) {
            if(key == "calibration_info") {
                endBlock();
                state_ = CamYamlState::IN_CALIBRATION_INFO;
                return;
            }
            if(key == "environment") {
                endBlock();
                state_ = CamYamlState::IN_ENVIRONMENT;
                return;
            }
            if(yamlIsCameraSetKey(key)) {
                // `cameras` (set 0) or `cameras` + suffix (an alternative parameter set). The
                // block is only taken as a set once its first sequence item turns out to carry
                // an id (see parseSequenceItem), so an unexpected shape adds nothing.
                endBlock();
                activeBlockKey_ = key;
                state_          = CamYamlState::IN_CAMERAS;
                return;
            }
            endBlock();
            state_ = CamYamlState::TOP;  // unrecognised top-level key: skipped from here on
            return;
        }

        // environment.temperature: per-camera calibration temperature
        if(key == "temperature"
           && (state_ == CamYamlState::IN_ENVIRONMENT || state_ == CamYamlState::IN_ENVIRONMENT_TEMPERATURE)) {
            state_ = CamYamlState::IN_ENVIRONMENT_TEMPERATURE;
            return;
        }

        // Sub-block transitions are only reachable from inside a camera: elsewhere (an unknown
        // map, a top-level block) they must never touch the camera parsed before.
        if(currentCamera_ != nullptr && inCameraState()) {
            if(key == "intrinsics") {
                state_ = CamYamlState::IN_CAMERA_INTRINSICS;
                return;
            }
            if(key == "distortion") {
                state_ = CamYamlState::IN_CAMERA_DISTORTION;
                return;
            }
            if(key == "extrinsics") {
                state_ = CamYamlState::IN_CAMERA_EXTRINSICS;
                return;
            }
        }

        switch(state_) {
        case CamYamlState::IN_ENVIRONMENT_TEMPERATURE:
            // "value_t: 32.48" lines inside "- sensor: ..." items
            if(key == "value_t" && !currentTempSensor_.empty()) {
                calibTemps_[currentTempSensor_] = std::stod(value);
            }
            break;
        case CamYamlState::IN_CAMERA:
            handleCamera(key, value);
            break;
        case CamYamlState::IN_CAMERA_INTRINSICS:
            handleIntrinsics(key, value);
            break;
        case CamYamlState::IN_CAMERA_DISTORTION:
            handleDistortion(key, value);
            break;
        case CamYamlState::IN_CAMERA_EXTRINSICS:
            handleExtrinsics(key, value);
            break;
        case CamYamlState::IN_EXTRINSICS_ROTATION:
            // The three rotation rows are sequence items, so nothing else moves the state
            // out of IN_EXTRINSICS_ROTATION: the following "translation: [...]" key:value
            // line must still be routed to the extrinsics handler, otherwise a cam_1 with
            // a non-zero translation would be dropped.
            //
            // Any OTHER key ends the extrinsics block and belongs to the camera level
            // again — camera-level keys such as `vcm_code` may follow `extrinsics` (that is
            // also the order toYaml() writes), so the key is re-dispatched through the
            // normal camera-field path. Swallowing it here would make vcm_code read back as
            // 0 and break the toYaml() → parseParamsYaml() round trip for every camera that
            // carries one.
            if(key == "rotation" || key == "translation") {
                handleExtrinsics(key, value);
                break;
            }
            state_ = CamYamlState::IN_CAMERA;
            handleKeyValue(key, value, indent);
            break;
        default:
            break;  // TOP / calibration_info / environment / cameras block head: skipped
        }
    }

    void parseSequenceItem(const std::string &stripped) {
        std::string content = yamlStrip(stripped.substr(1));  // Remove leading "- "

        switch(state_) {
        case CamYamlState::IN_ENVIRONMENT_TEMPERATURE: {
            // "- sensor: \"cam_0\"" / "- value_t: 32.48" pairs
            size_t colonPos = content.find(':');
            if(colonPos != std::string::npos) {
                std::string k = yamlStrip(content.substr(0, colonPos));
                std::string v = yamlStrip(content.substr(colonPos + 1));
                if(k == "sensor") {
                    currentTempSensor_ = yamlStripQuotes(v);
                } else if(k == "value_t" && !currentTempSensor_.empty()) {
                    calibTemps_[currentTempSensor_] = std::stod(v);
                }
            }
            return;
        }
        case CamYamlState::IN_CAMERAS: {
            // The head of a camera block: it is a model set only when it is a sequence whose
            // items carry an id, and the first item decides. Any other shape (a map, a sequence
            // of other scalars) is dropped as a whole rather than becoming cameras with bogus or
            // duplicated ids.
            size_t      colonPos = content.find(':');
            std::string itemKey;
            if(colonPos != std::string::npos) {
                itemKey = yamlStrip(content.substr(0, colonPos));
            }
            if(itemKey != "id") {
                endBlock();
                state_ = CamYamlState::TOP;  // the rest of this block is not camera data
                return;
            }
            startCamera(content);
            return;
        }
        case CamYamlState::IN_CAMERA:
        case CamYamlState::IN_CAMERA_INTRINSICS:
        case CamYamlState::IN_CAMERA_DISTORTION:
        case CamYamlState::IN_CAMERA_EXTRINSICS:
        case CamYamlState::IN_EXTRINSICS_ROTATION: {
            // Rotation matrix rows in IN_EXTRINSICS_ROTATION start with "["
            if(state_ == CamYamlState::IN_EXTRINSICS_ROTATION
               && !content.empty() && content.front() == '[') {
                std::vector<double> row = yamlParseInlineSequence(content);
                if(row.size() == 3 && currentCamera_ && rotationRow_ < 3) {
                    markNumberStyle(2, content);
                    for(int c = 0; c < 3; ++c) {
                        currentCamera_->extrinsics.rotation.m[rotationRow_][c] = row[c];
                    }
                    rotationRow_++;
                }
                return;
            }

            // Otherwise, start a new camera item - but only when the item really is one (its first
            // key is `id`). A stray sequence item (a storage-pad tail such as "- 1") must not create
            // a phantom camera with an empty id and abort the whole adaptation.
            const size_t      itemColon = content.find(':');
            const std::string itemKey   = itemColon == std::string::npos ? std::string()
                                                                       : yamlStrip(content.substr(0, itemColon));
            if(itemKey != "id") {
                endBlock();
                state_ = CamYamlState::TOP;
                return;
            }
            startCamera(content);
            return;
        }
        default:
            return;
        }
    }

    /// Begin one camera item of the active block and dispatch its first `key: value` pair. The
    /// block is committed to its model set here, so a block that never yields a camera (a map, a
    /// sequence without ids) creates no set and no camera at all.
    void startCamera(const std::string &content) {
        commitActiveSet();
        state_ = CamYamlState::IN_CAMERA;
        activeCameras().push_back(CameraParams());
        currentCamera_ = &activeCameras().back();

        size_t colonPos = content.find(':');
        if(colonPos != std::string::npos) {
            std::string k = yamlStrip(content.substr(0, colonPos));
            std::string v = yamlStrip(content.substr(colonPos + 1));
            handleCamera(k, v);
        }
    }

    /// Keep one unmodeled field verbatim (the raw source line) under @p section, and remember that
    /// its deeper-indented continuation lines belong to the same block.
    ///
    /// This is what lets a newer calibration format add a field (e.g. `reproj_err_rmse`) without a
    /// library change: the field is neither modeled nor dropped - it travels to the generated file
    /// byte for byte.
    void recordExtra(const std::string &section, size_t indent) {
        if(currentCamera_ == nullptr) {
            return;
        }
        ExtraYamlField extra;
        extra.section = section;
        extra.text    = currentRawLine_;
        currentCamera_->extra_fields.push_back(extra);
        extraIndent_  = static_cast<int>(indent);
        extraSection_ = section;
    }

    /// Reserve bit 0..3 of `reserved[0]` on CameraParams for the source's numeric notation
    /// (bit0 intrinsics, bit1 distortion, bit2 rotation, bit3 translation). Kept out of the public
    /// fields so the ABI does not grow for a presentation detail.
    static bool isScientificNumber(const std::string &text) {
        return text.find('e') != std::string::npos || text.find('E') != std::string::npos;
    }

    void markNumberStyle(int bit, const std::string &text) {
        if(currentCamera_ != nullptr && isScientificNumber(text)) {
            currentCamera_->reserved[0] |= (1 << bit);
        }
    }

    void handleCamera(const std::string &key, const std::string &value) {
        if(!currentCamera_) return;
        if(key == "id") {
            currentCamera_->camera_id = yamlStripQuotes(value);
            markSourceQuoted(key, value);
        } else if(key == "name") {
            currentCamera_->camera_name = yamlStripQuotes(value);
            markSourceQuoted(key, value);
        } else if(key == "distortion_model") {
            currentCamera_->distortion.model = yamlStripQuotes(value);
            markSourceQuoted(key, value);
        } else if(key == "image_width") currentCamera_->image_size.width = std::stoi(value);
        else if(key == "image_height") currentCamera_->image_size.height = std::stoi(value);
        else if(key == "vcm_code") currentCamera_->vcm_code = std::stoi(value);
        else if(key == "intrinsics") state_ = CamYamlState::IN_CAMERA_INTRINSICS;
        else if(key == "distortion") state_ = CamYamlState::IN_CAMERA_DISTORTION;
        else if(key == "extrinsics") state_ = CamYamlState::IN_CAMERA_EXTRINSICS;
        else recordExtra("", currentIndent_);
    }

    void handleIntrinsics(const std::string &key, const std::string &value) {
        if(!currentCamera_) return;
        markNumberStyle(0, value);
        if(key == "fx") currentCamera_->intrinsics.fx = std::stod(value);
        else if(key == "fy") currentCamera_->intrinsics.fy = std::stod(value);
        else if(key == "cx") currentCamera_->intrinsics.cx = std::stod(value);
        else if(key == "cy") currentCamera_->intrinsics.cy = std::stod(value);
        else recordExtra("intrinsics", currentIndent_);
    }

    void handleDistortion(const std::string &key, const std::string &value) {
        if(!currentCamera_) return;
        markNumberStyle(1, value);
        if(key == "k1") currentCamera_->distortion.k1 = std::stod(value);
        else if(key == "k2") currentCamera_->distortion.k2 = std::stod(value);
        else if(key == "k3") currentCamera_->distortion.k3 = std::stod(value);
        else if(key == "k4") currentCamera_->distortion.k4 = std::stod(value);
        else if(key == "k5") currentCamera_->distortion.k5 = std::stod(value);
        else if(key == "k6") currentCamera_->distortion.k6 = std::stod(value);
        else if(key == "p1") currentCamera_->distortion.p1 = std::stod(value);
        else if(key == "p2") currentCamera_->distortion.p2 = std::stod(value);
        else recordExtra("distortion", currentIndent_);
    }

    void handleExtrinsics(const std::string &key, const std::string &value) {
        if(!currentCamera_) return;
        if(key == "rotation") {
            state_       = CamYamlState::IN_EXTRINSICS_ROTATION;
            rotationRow_ = 0;
        } else if(key == "translation") {
            markNumberStyle(3, value);
            std::vector<double> t = yamlParseInlineSequence(value);
            if(t.size() == 3) {
                currentCamera_->extrinsics.translation.x = t[0];
                currentCamera_->extrinsics.translation.y = t[1];
                currentCamera_->extrinsics.translation.z = t[2];
            }
        } else {
            recordExtra("extrinsics", currentIndent_);
        }
    }
};

// ============================================================================
// params_imu.yaml Parser State Machine
// ============================================================================

enum class ImuYamlState {
    TOP,
    IN_CAM0,
    IN_CAM0_T_CAM_IMU,
    IN_IMU0,   // passthrough: captured verbatim
};

/**
 * @brief Minimal line-by-line parser for params_imu.yaml.
 *
 * Models the camera block (intrinsics, resolution, distortion, T_cam_imu,
 * timeshift) - the master camera, always `cam_0` - and the gravity vector; the
 * imu0 block is captured verbatim as passthrough text.
 */
class ImuYamlParser {
public:
    CameraImuParams parse(const std::string &content) {
        std::istringstream stream(content);
        std::string        line;
        int                lineNum = 0;

        while(std::getline(stream, line)) {
            lineNum++;

            if(!line.empty() && line.back() == '\r') {
                line.pop_back();
            }

            // Continuation of a multi-line inline sequence ([...] wrapped across
            // lines, as in the OpenCV-style result-imu.yaml). Accumulate until
            // the ']' closes the bracket.
            if(!pendingValue_.empty()) {
                if(yamlIsComment(line)) {
                    continue;
                }
                pendingValue_ += " ";
                pendingValue_ += yamlStrip(line);
                // A device that pads an odd-sized file may glue the pad byte straight after the
                // closing bracket (`9.805...e+00 ]g`). The value still ends at `]`; everything
                // after it is storage padding, so finalize there instead of leaving the sequence
                // "unterminated" (which used to abort the whole run).
                const size_t closeBracket = pendingValue_.find(']');
                if(closeBracket != std::string::npos) {
                    pendingValue_.erase(closeBracket + 1);
                    finalizePendingSequence();
                }
                continue;
            }

            // imu0 passthrough: capture every indented line verbatim until a
            // top-level key (no leading whitespace) ends the block.
            if(state_ == ImuYamlState::IN_IMU0) {
                if(line.empty()) {
                    ++pendingBlankLines_;  // keep a blank INSIDE the block, drop a separator one
                    continue;
                }
                if(line[0] == ' ' || line[0] == '\t') {
                    while(pendingBlankLines_ > 0) {
                        data_.imu0_text += '\n';
                        --pendingBlankLines_;
                    }
                    data_.imu0_text += line;
                    data_.imu0_text += '\n';
                    continue;
                }
                pendingBlankLines_ = 0;
                state_ = ImuYamlState::TOP;
            }

            // An unmodeled TOP-LEVEL block (`key:` + indented body, e.g. a future bundle the
            // calibration tool appends) is kept verbatim, so a newer format needs no library
            // change. The OpenCV flavour lines (`%YAML:1.0`, `---`), comments outside a block and
            // storage-pad lines (`g`, `gt`, `1`) are NOT blocks and stay dropped - which keeps
            // every existing file's output byte-identical.
            if(extraBlockIndent_ >= 0) {
                // A BLANK line inside a block does not end it: YAML allows blank lines in a block
                // body, and dropping one would also drop everything after it (a new-format
                // calibration_info could then lose its format_version, which silently disables the
                // "no compensation for newly produced units" rule). Keep the blank line verbatim,
                // but drop a blank line that merely separates two top-level blocks.
                if(line.empty()) {
                    ++pendingBlankLines_;
                    continue;
                }
                if(line[0] == ' ' || line[0] == '\t') {
                    while(pendingBlankLines_ > 0) {
                        appendExtraBlockLine(std::string());
                        --pendingBlankLines_;
                    }
                    appendExtraBlockLine(magIndentContinuation_ ? ("   " + line) : line);
                    continue;
                }
                // A known production anomaly: some calibration runs wrote T_imu_mag (or the typo
                // T_img_mag) at column 0, i.e. as a sibling of mag0 instead of inside it. Detect it
                // while mag0 is still the block being captured, indent it and its body, and keep it
                // inside mag0 - the output then has the same structure as a normal file.
                if(currentExtraBlockKey_ == "mag0" && isMagTransformKey(line)) {
                    pendingBlankLines_ = 0;
                    appendExtraBlockLine("   " + line);
                    magIndentContinuation_ = true;
                    continue;
                }
                pendingBlankLines_ = 0;
                extraBlockIndent_ = -1;  // a new top-level line ends the block; handled below
                currentExtraBlockKey_.clear();
                magIndentContinuation_ = false;
            }
            if(state_ != ImuYamlState::IN_IMU0 && isUnmodeledTopLevelBlockStart(line)) {
                pendingBlankLines_ = 0;  // a separator blank never enters a NEW block
                state_            = ImuYamlState::TOP;  // an unknown top-level key ends cam0
                extraBlockIndent_ = 0;
                currentExtraBlockKey_ = topLevelKeyOf(line);
                magIndentContinuation_ = false;
                data_.block_order.push_back(currentExtraBlockKey_);
                appendExtraBlockLine(line);
                continue;
            }

            if(line.empty() || yamlIsComment(line)) {
                continue;
            }

            try {
                parseLine(line);
            } catch(const std::exception &e) {
                throw std::runtime_error("Line " + std::to_string(lineNum) + ": " + e.what());
            }
        }

        // Drop the trailing newline of the captured imu0 block
        while(!data_.imu0_text.empty() && data_.imu0_text.back() == '\n') {
            data_.imu0_text.pop_back();
        }
        return data_;
    }

private:
    CameraImuParams data_;
    ImuYamlState   state_ = ImuYamlState::TOP;
    int            extraBlockIndent_ = -1;  ///< top-level unmodeled block being captured (-1 = none)
    std::string    currentExtraBlockKey_;    ///< key of the block currently captured (for the mag0 anomaly)
    bool           magIndentContinuation_ = false;  ///< inside a merged T_imu_mag/T_img_mag body
    int            pendingBlankLines_ = 0;  ///< blank lines seen inside a block: kept only if more body follows
    int            tRow_  = 0;
    std::string    pendingValue_;  // multi-line inline sequence being accumulated
    std::string    pendingKey_;    // owning key ("" = T_cam_imu row)

    void appendExtraBlockLine(const std::string &line) {
        if(!data_.extra_blocks.empty()) {
            data_.extra_blocks += '\n';
        }
        data_.extra_blocks += line;
    }

    /// Key part of a top-level block header, without the colon/value.
    static std::string topLevelKeyOf(const std::string &line) {
        const std::string stripped = yamlStrip(line);
        const size_t      colon    = stripped.find(':');
        return yamlStrip(stripped.substr(0, colon));
    }

    /// True for a T_imu_mag / T_img_mag block header at column 0. T_img_mag is a known typo in a
    /// few production runs; both are treated as the mag0 transform.
    static bool isMagTransformKey(const std::string &line) {
        if(line.empty() || line[0] == ' ' || line[0] == '\t') {
            return false;
        }
        const std::string key = topLevelKeyOf(line);
        return key == "T_imu_mag" || key == "T_img_mag";
    }

    /// True for the head of a top-level block the IMU model does not know (`key:` at column 0).
    /// `camN`, `imu0`, `gravity`, the OpenCV directive (`%YAML:1.0`), comments and bare pad scalars
    /// are all excluded.
    bool isUnmodeledTopLevelBlockStart(const std::string &line) const {
        if(line.empty() || line[0] == ' ' || line[0] == '\t' || line[0] == '#') {
            return false;
        }
        const std::string stripped = yamlStrip(line);
        if(yamlIsSequenceItem(stripped)) {
            return false;  // a list item is not a block head (and a top-level sequence would be invalid)
        }
        const size_t      colon    = stripped.find(':');
        if(colon == std::string::npos) {
            return false;
        }
        const std::string key = yamlStrip(stripped.substr(0, colon));
        if(key.empty() || key[0] == '%' || key[0] == ':' || key == "---" || key == "...") {
            return false;
        }
        if(key == "imu0" || key == "gravity" || isCameraBlockKey(key)) {
            return false;
        }
        // The cam0 block's own fields stay with cam0 even when the source writes one of them at
        // column 0 (OpenCV-style files do that for `timeshift_cam_imu:`); a field the camera block
        // gains later is written INDENTED and is captured by the cam0 path anyway.
        static const char *const cam0Fields[] = {"T_cam_imu",    "timeshift_cam_imu", "camera_model",
                                                 "intrinsics",   "distortion_model",  "distortion_coeffs",
                                                 "lineDelay",    "resolution",        "rostopic",
                                                 "baseline"};
        for(const char *field : cam0Fields) {
            if(key == field) {
                return false;
            }
        }
        return true;
    }

    // ------------------------------------------------------------------
    // Camera block key: recognised by the `cam` prefix - any key of at least
    // four characters that starts with "cam" (in the shipped files always
    // cam0; cam2, cam7, ... are accepted the same way). The master camera is
    // always cam_0, so the key is recognized but not recorded; the block is
    // re-emitted as `cam0:`.
    // ------------------------------------------------------------------

    static bool isCameraBlockKey(const std::string &key) {
        if(key.size() < 4 || key.compare(0, 3, "cam") != 0) {
            return false;
        }
        for(size_t i = 3; i < key.size(); ++i) {
            if(std::isdigit(static_cast<unsigned char>(key[i])) == 0) {
                return false;
            }
        }
        return true;
    }

    // ------------------------------------------------------------------
    // Multi-line inline sequence support ([...] wrapped across lines)
    // ------------------------------------------------------------------

    static bool startsBracketUnclosed(const std::string &value) {
        return !value.empty() && value.front() == '[' && value.back() != ']';
    }

    void finalizePendingSequence() {
        std::string value = pendingValue_;
        std::string key   = pendingKey_;
        pendingValue_.clear();
        pendingKey_.clear();

        if(key.empty()) {
            markNumberTokens(tRow_ * 4, value, 4);  // a T_cam_imu row
        } else if(key == "gravity") {
            markNumberStyle(15, value);
        }

        if(key.empty()) {
            // A T_cam_imu matrix row
            std::vector<double> row = yamlParseInlineSequence(value);
            if(row.size() == 4 && tRow_ < 3) {
                for(int c = 0; c < 3; ++c) {
                    data_.T_cam_imu.rotation.m[tRow_][c] = row[c];
                }
                if(tRow_ == 0) data_.T_cam_imu.translation.x = row[3];
                else if(tRow_ == 1) data_.T_cam_imu.translation.y = row[3];
                else if(tRow_ == 2) data_.T_cam_imu.translation.z = row[3];
                tRow_++;
            }
            return;
        }

        if(key == "gravity") {
            std::vector<double> g = yamlParseInlineSequence(value);
            if(g.size() == 3) {
                data_.gravity = g;
            }
            return;
        }
        finalizeCam0Sequence(key, value);
    }

    /// Same reserved[0] convention as CameraParams, for CameraImuParams:
    /// bit0 T_cam_imu, bit1 timeshift_cam_imu, bit2 intrinsics, bit3 distortion_coeffs, bit4 gravity.
    static bool isScientificNumber(const std::string &text) {
        return text.find('e') != std::string::npos || text.find('E') != std::string::npos;
    }

    void markNumberStyle(int bit, const std::string &text) {
        if(isScientificNumber(text)) {
            data_.reserved[0] |= (1 << bit);
        }
    }

    void markNumberTokens(int baseBit, const std::string &text, int count) {
        const std::vector<bool> styles = yamlScientificTokens(text);
        for(int i = 0; i < count && i < static_cast<int>(styles.size()); ++i) {
            if(styles[i]) {
                data_.reserved[0] |= (1 << (baseBit + i));
            }
        }
    }

    void parseLine(const std::string &line) {
        std::string stripped = yamlStrip(line);

        if(yamlIsSequenceItem(stripped)) {
            std::string content = yamlStrip(stripped.substr(1));
            if(state_ == ImuYamlState::IN_CAM0_T_CAM_IMU) {
                markNumberTokens(tRow_ * 4, content, 4);
                if(startsBracketUnclosed(content)) {
                    pendingValue_ = content;
                    pendingKey_.clear();  // a T_cam_imu row
                } else {
                    std::vector<double> row = yamlParseInlineSequence(content);
                    if(row.size() == 4 && tRow_ < 3) {
                        for(int c = 0; c < 3; ++c) {
                            data_.T_cam_imu.rotation.m[tRow_][c] = row[c];
                        }
                        if(tRow_ == 0) data_.T_cam_imu.translation.x = row[3];
                        else if(tRow_ == 1) data_.T_cam_imu.translation.y = row[3];
                        else if(tRow_ == 2) data_.T_cam_imu.translation.z = row[3];
                        tRow_++;
                    }
                }
            }
            return;
        }

        size_t colonPos = stripped.find(':');
        if(colonPos == std::string::npos) {
            return;
        }

        std::string key = yamlStrip(stripped.substr(0, colonPos));
        std::string value;
        if(colonPos + 1 < stripped.size()) {
            value = yamlStrip(stripped.substr(colonPos + 1));
        }

        if(isCameraBlockKey(key)) {
            // The camera block. The master camera is ALWAYS cam_0 (params_imu.yaml is written with
            // it first), so the key is not recorded: the block is re-emitted as `cam0:`.
            data_.block_order.push_back("cam0");
            state_ = ImuYamlState::IN_CAM0;
            return;
        }
        if(key == "imu0") {
            data_.block_order.push_back("imu0");
            state_ = ImuYamlState::IN_IMU0;
            return;
        }
        if(key == "gravity") {
            data_.block_order.push_back("gravity");
            markNumberStyle(15, value);
            if(startsBracketUnclosed(value)) {
                pendingValue_ = value;
                pendingKey_   = "gravity";
            } else {
                std::vector<double> g = yamlParseInlineSequence(value);
                if(g.size() == 3) {
                    data_.gravity = g;
                }
            }
            return;
        }

        // cam0 scalar/list keys may appear while still inside the T_cam_imu block
        // (the sequence ends as soon as a non "- [" line shows up).
        if(state_ == ImuYamlState::IN_CAM0 || state_ == ImuYamlState::IN_CAM0_T_CAM_IMU) {
            handleCam0(key, value);
        }
    }

    void handleCam0(const std::string &key, const std::string &value) {
        if(key == "T_cam_imu") {
            state_ = ImuYamlState::IN_CAM0_T_CAM_IMU;
            tRow_  = 0;
            data_.cam0_order.push_back(key);
        } else if(key == "timeshift_cam_imu") {
            data_.timeshift_cam_imu = std::stod(value);
            markNumberStyle(12, value);
            data_.cam0_order.push_back(key);
        } else if(key == "intrinsics" || key == "distortion_coeffs" || key == "resolution") {
            if(key == "intrinsics") markNumberStyle(13, value);
            if(key == "distortion_coeffs") markNumberStyle(14, value);
            data_.cam0_order.push_back(key);
            if(startsBracketUnclosed(value)) {
                pendingValue_ = value;
                pendingKey_   = key;
            } else {
                finalizeCam0Sequence(key, value);
            }
        } else if(key == "distortion_model") {
            data_.distortion_model = yamlStripQuotes(value);
            data_.cam0_order.push_back(key);
        } else {
            // Non-modeled cam0 field (camera_model / lineDelay / rostopic /
            // baseline ...): preserve it for re-output.
            if(startsBracketUnclosed(value)) {
                pendingValue_ = value;
                pendingKey_   = key;
            } else {
                data_.cam0_order.push_back(key + ": " + value);
            }
        }
    }

    void finalizeCam0Sequence(const std::string &key, const std::string &value) {
        if(key == "intrinsics") {
            std::vector<double> k = yamlParseInlineSequence(value);
            if(k.size() == 4) {
                // params_imu.yaml order is [cx, cy, fx, fy] (OpenCV-style IMU
                // format); the struct stores fx/fy/cx/cy separately.
                data_.intrinsics.cx = k[0];
                data_.intrinsics.cy = k[1];
                data_.intrinsics.fx = k[2];
                data_.intrinsics.fy = k[3];
            }
        } else if(key == "distortion_coeffs") {
            data_.distortion_coeffs = yamlParseInlineSequence(value);
        } else if(key == "resolution") {
            std::vector<double> r = yamlParseInlineSequence(value);
            if(r.size() == 2) {
                data_.resolution.width  = static_cast<int>(r[0]);
                data_.resolution.height = static_cast<int>(r[1]);
            }
        } else {
            // Non-modeled cam0 field with a (possibly multi-line) value
            data_.cam0_order.push_back(key + ": " + value);
        }
    }
};

// ============================================================================
// params_imu.yaml IMU-intrinsics Parser (imu0 block)
// ============================================================================

/**
 * @brief Minimal line-by-line parser for the IMU's own intrinsics in the `imu0`
 *        block of params_imu.yaml.
 *
 * Completely self-contained and independent from ImuYamlParser: it walks the imu0
 * subtree (nested `accelerometer` / `gyroscope` blocks, `- [ ... ]` matrix rows and
 * inline sequences wrapped across lines) plus the top-level `gravity` vector, and
 * ignores everything else. Indentation is used only to tell "still inside imu0"
 * from "back at the top level" (a key at or above the `imu0:` indent ends the
 * block), so both indentation styles that appear in the shipped product files parse:
 * 3 spaces and 2 spaces.
 *
 * Tolerant of missing keys - a key that is not there keeps its default - and of
 * malformed rows/sequences under unmodeled matrices (T_imu_body, Ma_gyr), which are
 * skipped. Only a malformed numeric value under a recognized key throws, exactly
 * like ImuYamlParser.
 *
 * A modeled 3x3 (M_acc / M_gyr / C_gyro_i / temp_slope) is REJECTED AS A WHOLE when
 * its content is malformed, instead of silently keeping a partially filled matrix:
 * a `- [ ... ]` row with a number count other than 3, an inline sequence with a
 * number count other than 9 and an inline sequence left unterminated at end of file
 * all throw std::runtime_error (with the "Line N: " prefix). Both matrix spellings
 * are accepted: three `- [ a, b, c ]` rows, or the inline 9-number form
 * `key: [ a, b, c, d, e, f, g, h, i ]` (which may also wrap across lines).
 *
 * A noise sub-block (`accelerometer` / `gyroscope`) is only closed by a DEDENT (a key
 * at or left of the sub-block's own indent) or by a new known sub-block - never by an
 * unrecognised key inside it, so keys a future file adds do not silently shadow the
 * recognised keys that follow them.
 *
 * `gravity` is only recognised OUTSIDE the imu0 subtree: an `imu0.gravity` (IMU frame)
 * is never taken for the unified world-frame vector.
 */
class ImuIntrinsicsParser {
public:
    ImuIntrinsics parse(const std::string &content) {
        initDefaults();

        std::istringstream stream(content);
        std::string        line;
        int                lineNum = 0;

        while(std::getline(stream, line)) {
            lineNum++;

            if(!line.empty() && line.back() == '\r') {
                line.pop_back();
            }

            // The continuation path is INSIDE the try: a malformed token in a wrapped
            // sequence must report the same "Line N: ..." std::runtime_error as a
            // single-line value, instead of escaping as a raw std::invalid_argument.
            try {
                // Continuation of an inline sequence / matrix row wrapped across lines
                // (params_imu.yaml wraps gravity, AccBias, GyrBias and most matrix rows).
                if(!pendingValue_.empty()) {
                    if(yamlIsComment(line)) {
                        continue;
                    }
                    pendingValue_ += " ";
                    pendingValue_ += yamlStrip(line);
                    // Same storage-pad tolerance as parseImuYaml(): a byte glued after the
                    // closing bracket is padding, not part of the wrapped vector.
                    const size_t closeBracket = pendingValue_.find(']');
                    if(closeBracket != std::string::npos) {
                        pendingValue_.erase(closeBracket + 1);
                        finalizePending();
                    }
                    continue;
                }

                if(line.empty() || yamlIsComment(line)) {
                    continue;
                }

                parseLine(line);
            } catch(const std::exception &e) {
                throw std::runtime_error("Line " + std::to_string(lineNum) + ": " + e.what());
            }
        }

        // An inline sequence still open at end of file is structurally malformed:
        // report it rather than silently keeping the default of a half-filled value.
        if(!pendingValue_.empty()) {
            throw std::runtime_error("Line " + std::to_string(lineNum) + ": unterminated inline sequence for '"
                                     + pendingKey_ + "'");
        }

        // M_acc is flattened row-major and used as-is: AccCalib = M_acc * AccRaw - AccBias.
        for(int i = 0; i < 9; ++i) {
            result_.accel.scale_misalignment[i] = mAcc_[i];
        }
        // GyrCalib = M_gyr * (C_gyro_i * GyrRaw) - GyroBias, so the flattened
        // row-major scale/misalignment matrix is the product M_gyr * C_gyro_i.
        // Both factors default to the identity, so an imu0 block without them yields
        // the identity - not a zero matrix, which would nullify the signal.
        multiply3(mGyr_, cGyroI_, result_.gyro.scale_misalignment);
        return result_;
    }

private:
    ImuIntrinsics result_;
    bool          inImu0_;       ///< inside the imu0 subtree
    size_t        imu0Indent_;   ///< indent of the `imu0:` key (block ends at or above it)
    std::string   blockName_;    ///< "accelerometer" / "gyroscope" ("" = none)
    size_t        blockIndent_;  ///< indent of the sub-block key (an unknown key deeper than this stays in the block)
    std::string   matrixKey_;    ///< M_acc / M_gyr / C_gyro_i / temp_slope whose rows follow ("" = none)
    double       *matrixTarget_; ///< destination of matrixKey_, or nullptr for an unmodeled matrix
    int           matrixRow_;    ///< next row index of matrixKey_
    double        mAcc_[9];      ///< imu0.M_acc (identity by default)
    double        mGyr_[9];      ///< imu0.M_gyr (identity by default)
    double        cGyroI_[9];    ///< imu0.C_gyro_i (identity by default)
    std::string   pendingValue_;  ///< inline sequence being accumulated across lines
    std::string   pendingKey_;    ///< owning key of pendingValue_
    int           pendingRow_;    ///< row index when pendingValue_ is a matrix row, else -1

    // ------------------------------------------------------------------
    // Small helpers
    // ------------------------------------------------------------------

    static size_t indentOf(const std::string &line) {
        size_t i = 0;
        while(i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
            ++i;
        }
        return i;
    }

    static bool startsBracketUnclosed(const std::string &value) {
        return !value.empty() && value.front() == '[' && value.back() != ']';
    }

    static bool isNoiseKey(const std::string &key) {
        return key == "noise_density" || key == "random_walk" || key == "reference_temp";
    }

    static void identity9(double (&m)[9]) {
        for(int i = 0; i < 9; ++i) {
            m[i] = 0.0;
        }
        m[0] = 1.0;
        m[4] = 1.0;
        m[8] = 1.0;
    }

    static void multiply3(const double (&a)[9], const double (&b)[9], double (&out)[9]) {
        for(int r = 0; r < 3; ++r) {
            for(int c = 0; c < 3; ++c) {
                double sum = 0.0;
                for(int k = 0; k < 3; ++k) {
                    sum += a[r * 3 + k] * b[k * 3 + c];
                }
                out[r * 3 + c] = sum;
            }
        }
    }

    /// Every field explicitly initialized: scale_misalignment to the identity (see
    /// the header of parseImuIntrinsics), temp_slope / bias / gravity / noise to 0,
    /// mag to all zeros with has_mag = false.
    void initDefaults() {
        AccelIntrinsics &accel = result_.accel;
        accel.noise_density  = 0.0;
        accel.random_walk    = 0.0;
        accel.reference_temp = 0.0;
        for(int i = 0; i < 3; ++i) {
            accel.bias[i]    = 0.0;
            accel.gravity[i] = 0.0;
        }
        for(int i = 0; i < 9; ++i) {
            accel.temp_slope[i] = 0.0;
        }

        GyroIntrinsics &gyro = result_.gyro;
        gyro.noise_density  = 0.0;
        gyro.random_walk    = 0.0;
        gyro.reference_temp = 0.0;
        for(int i = 0; i < 3; ++i) {
            gyro.bias[i] = 0.0;
        }
        for(int i = 0; i < 9; ++i) {
            gyro.temp_slope[i] = 0.0;
        }

        MagIntrinsics &mag = result_.mag;
        mag.reference_temp = 0.0;
        for(int i = 0; i < 9; ++i) {
            mag.temp_slope[i]   = 0.0;
            mag.misalignment[i] = 0.0;
            mag.soft_iron[i]    = 0.0;
        }
        for(int i = 0; i < 3; ++i) {
            mag.scale[i]     = 0.0;
            mag.hard_iron[i] = 0.0;
        }
        result_.has_mag = false;  // no magnetometer section in params_imu.yaml yet

        identity9(mAcc_);
        identity9(mGyr_);
        identity9(cGyroI_);
        for(int i = 0; i < 9; ++i) {
            result_.accel.scale_misalignment[i] = mAcc_[i];
            result_.gyro.scale_misalignment[i]  = mGyr_[i];
        }

        inImu0_       = false;
        imu0Indent_   = 0;
        blockIndent_  = 0;
        matrixRow_    = 0;
        matrixTarget_ = nullptr;
        pendingRow_   = -1;
        blockName_.clear();
        matrixKey_.clear();
        pendingValue_.clear();
        pendingKey_.clear();
    }

    // ------------------------------------------------------------------
    // Line dispatch
    // ------------------------------------------------------------------

    void parseLine(const std::string &line) {
        std::string stripped = yamlStrip(line);
        const size_t indent  = indentOf(line);

        if(yamlIsSequenceItem(stripped)) {
            if(inImu0_) {
                handleSequenceItem(yamlStrip(stripped.substr(1)));
            }
            return;
        }

        size_t colonPos = stripped.find(':');
        if(colonPos == std::string::npos) {
            return;  // "%YAML:1.0" has a colon; "---" does not - skipped here
        }

        std::string key = yamlStrip(stripped.substr(0, colonPos));
        std::string value;
        if(colonPos + 1 < stripped.size()) {
            value = yamlStrip(stripped.substr(colonPos + 1));
        }

        if(key == "imu0") {
            inImu0_       = true;
            imu0Indent_   = indent;
            blockName_.clear();
            matrixKey_.clear();
            matrixTarget_ = nullptr;
            matrixRow_    = 0;
            return;
        }

        // A key at or above the imu0 level ends the imu0 subtree (in params_imu.yaml
        // that is the top-level `gravity:` line that follows the block).
        if(inImu0_ && indent <= imu0Indent_) {
            inImu0_ = false;
            blockName_.clear();
            matrixKey_.clear();
            matrixTarget_ = nullptr;
        }

        if(!inImu0_) {
            // `gravity` is the UNIFIED WORLD-FRAME vector (calibration-board plane 0)
            // and only exists at the top level: an `imu0.gravity` is in the IMU frame
            // and must never be mistaken for it, hence the check happens only here,
            // outside the imu0 subtree.
            if(key == "gravity") {
                handleInlineValue(key, value);
            }
            return;  // cam0 / other top-level sections are not modeled here
        }

        handleImu0Key(key, value, indent);
    }

    void handleImu0Key(const std::string &key, const std::string &value, size_t indent) {
        // A key line never belongs to a `- [ ... ]` matrix block: matrix content is
        // made of sequence items, routed by handleSequenceItem().
        matrixKey_.clear();
        matrixTarget_ = nullptr;
        matrixRow_    = 0;

        // A noise sub-block is closed by a DEDENT (a key at or left of the sub-block's
        // indent) or by a new known sub-block below - never by an unrecognised key
        // inside it. Otherwise a key a future file adds between two recognised keys
        // would silently drop everything after it.
        if((blockName_ == "accelerometer" || blockName_ == "gyroscope") && indent > blockIndent_) {
            const bool isAccel = (blockName_ == "accelerometer");
            if(isNoiseKey(key)) {
                noiseSlot(isAccel, key) = std::stod(value);
                return;
            }
            if(key == "temp_slope") {
                startMatrix(key, isAccel ? result_.accel.temp_slope : result_.gyro.temp_slope, value);
                return;
            }
            return;  // unknown key inside the sub-block: ignored here, preserved by parseImuYaml()
        }

        blockName_.clear();  // any key at the sub-block's own indent ends the noise sub-block

        if(key == "accelerometer" || key == "gyroscope") {
            blockName_   = key;
            blockIndent_ = indent;
            return;
        }

        if(key == "AccBias" || key == "GyrBias") {
            handleInlineValue(key, value);
            return;
        }

        if(key == "M_acc" || key == "M_gyr" || key == "C_gyro_i") {
            startMatrix(key, matrixTargetFor(key), value);
            return;
        }

        // imu_model / update_rate / T_imu_body / time_offset / Ma_gyr plus any key a
        // future file adds: not modeled here, preserved verbatim by parseImuYaml().
    }

    /// Reference to the noise parameter `key` of the accelerometer (`isAccel == true`)
    /// or gyroscope intrinsics; only called for isNoiseKey() keys.
    double &noiseSlot(bool isAccel, const std::string &key) {
        if(isAccel) {
            if(key == "noise_density") return result_.accel.noise_density;
            if(key == "random_walk") return result_.accel.random_walk;
            return result_.accel.reference_temp;
        }
        if(key == "noise_density") return result_.gyro.noise_density;
        if(key == "random_walk") return result_.gyro.random_walk;
        return result_.gyro.reference_temp;
    }

    /// Destination of a modeled top-level 3x3 key, or nullptr when it is one of the
    /// sub-block scoped keys (temp_slope, resolved from the enclosing block).
    double *matrixTargetFor(const std::string &key) {
        if(key == "M_acc") return mAcc_;
        if(key == "M_gyr") return mGyr_;
        if(key == "C_gyro_i") return cGyroI_;
        return nullptr;
    }

    static bool isMatrixKey(const std::string &key) {
        return key == "M_acc" || key == "M_gyr" || key == "C_gyro_i" || key == "temp_slope";
    }

    /// Begin a modeled 3x3 matrix. `value` is empty when the three `- [ ... ]` rows
    /// follow, an inline sequence on this line (`[ ... 9 numbers ... ]`) or the start
    /// of an inline sequence wrapped across lines.
    void startMatrix(const std::string &key, double *target, const std::string &value) {
        matrixKey_    = key;
        matrixTarget_ = target;
        matrixRow_    = 0;
        if(value.empty()) {
            return;
        }
        if(startsBracketUnclosed(value)) {
            pendingValue_ = value;
            pendingKey_   = key;
            pendingRow_   = -1;  // the inline 9-number form, not a single row
            return;
        }
        storeInlineMatrix(key, yamlParseInlineSequence(value));
    }

    void handleSequenceItem(const std::string &content) {
        if(matrixKey_.empty() || matrixTarget_ == nullptr || matrixRow_ >= 3) {
            return;  // a row of an unmodeled matrix (T_imu_body, Ma_gyr) or a 4th row
        }
        if(startsBracketUnclosed(content)) {
            pendingValue_ = content;
            pendingKey_   = matrixKey_;
            pendingRow_   = matrixRow_;
            return;
        }
        storeMatrixRow(matrixRow_, yamlParseInlineSequence(content));
        ++matrixRow_;
    }

    /// Dispatch an inline `key: [ ... ]` value, accumulating it across lines when the
    /// closing bracket is not on the same line.
    void handleInlineValue(const std::string &key, const std::string &value) {
        if(startsBracketUnclosed(value)) {
            pendingValue_ = value;
            pendingKey_   = key;
            pendingRow_   = -1;
            return;
        }
        applyKeyValue(key, value);
    }

    void finalizePending() {
        const std::string value = pendingValue_;
        const std::string key   = pendingKey_;
        const int         row   = pendingRow_;
        pendingValue_.clear();
        pendingKey_.clear();
        pendingRow_ = -1;

        if(row >= 0) {
            storeMatrixRow(row, yamlParseInlineSequence(value));
            matrixRow_ = row + 1;
            return;
        }
        if(isMatrixKey(key)) {
            storeInlineMatrix(key, yamlParseInlineSequence(value));
            return;
        }
        applyKeyValue(key, value);
    }

    void applyKeyValue(const std::string &key, const std::string &value) {
        double *target = nullptr;
        if(key == "gravity") {
            target = result_.accel.gravity;  // unified world frame (calibration-board plane 0)
        } else if(key == "AccBias") {
            target = result_.accel.bias;
        } else if(key == "GyrBias") {
            target = result_.gyro.bias;
        }
        if(target == nullptr) {
            return;
        }
        const std::vector<double> v = yamlParseInlineSequence(value);
        if(v.size() != 3) {
            return;  // malformed sequence: keep the default, like ImuYamlParser does
        }
        for(int i = 0; i < 3; ++i) {
            target[i] = v[i];
        }
    }

    /// Store the inline `key: [ 9 numbers ]` spelling of a modeled 3x3, rejected as a
    /// whole (keeping no partial matrix) when it does not carry exactly 9 numbers.
    void storeInlineMatrix(const std::string &key, const std::vector<double> &v) {
        if(v.size() != 9) {
            throwMalformedMatrix(key, "expected 9 numbers, got " + std::to_string(v.size()));
        }
        if(matrixTarget_ == nullptr) {
            return;
        }
        for(int i = 0; i < 9; ++i) {
            matrixTarget_[i] = v[i];
        }
    }

    /// Store one `- [ ... ]` row of a modeled 3x3 matrix, flattened row-major. A row
    /// that is not exactly 3 numbers rejects the whole matrix (see the class comment).
    void storeMatrixRow(int row, const std::vector<double> &v) {
        if(matrixTarget_ == nullptr || row < 0 || row >= 3) {
            return;
        }
        if(v.size() != 3) {
            throwMalformedMatrix(matrixKey_, "row " + std::to_string(row + 1) + " has " + std::to_string(v.size())
                                                 + " numbers, expected 3");
        }
        for(int c = 0; c < 3; ++c) {
            matrixTarget_[row * 3 + c] = v[c];
        }
    }

    static void throwMalformedMatrix(const std::string &key, const std::string &detail) {
        throw std::runtime_error(key + ": malformed 3x3 matrix (" + detail + ")");
    }
};

}  // namespace internal
}  // namespace camadapt
