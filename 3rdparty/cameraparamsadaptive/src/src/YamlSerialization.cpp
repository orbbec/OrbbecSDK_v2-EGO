// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file YamlSerialization.cpp
 * @brief Implementation of YAML parsing and serialization for params_cam.yaml / params_imu.yaml.
 */

#include "camadapt/YamlSerialization.h"

#include "YamlParser.hpp"
#include "camadapt/CamParamsAPI.h"
#include "camadapt/FileIo.h"
#include "camadapt/ParamTransform.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <vector>

namespace camadapt {

// ============================================================================
// YAML Parsing
// ============================================================================

CalibrationData parseParamsYaml(const std::string &yamlContent) {
    internal::YamlParser parser;
    return parser.parse(yamlContent);
}

CameraImuParams parseImuYaml(const std::string &yamlContent) {
    internal::ImuYamlParser parser;
    return parser.parse(yamlContent);
}

ImuIntrinsics parseImuIntrinsics(const std::string &yamlContent) {
    internal::ImuIntrinsicsParser parser;
    return parser.parse(yamlContent);
}

// ============================================================================
// YAML Serialization
// ============================================================================

namespace {

/**
 * @brief Render one double with the shortest text that parses back to exactly the same value.
 *
 * The generated YAML is a data file: rounding to 6 or 9 decimals silently loses calibration data.
 * 17 significant digits (max_digits10 for IEEE-754 double) round-trip every finite double; shorter
 * forms are preferred while they still reparse to the identical bit pattern.
 */
bool styleBit(int reserved0, int bit) {
    return (reserved0 & (1 << bit)) != 0;
}

/**
 * @brief Render @p value in the source's notation: shortest scientific or plain text that parses
 * back to the exact same double.
 *
 * `scientific` comes from the source token's `e/E` (recorded in reserved[0] by the parsers), so an
 * output field keeps the same notation as the file it came from while losing no precision.
 */
std::string formatNumber(double value, bool scientific) {
    if(value == 0.0) {
        return "0";
    }
    char buffer[64];
    if(scientific) {
        for(int decimals = 0; decimals <= 16; ++decimals) {
            std::snprintf(buffer, sizeof(buffer), "%.*e", decimals, value);
            if(std::strtod(buffer, nullptr) == value) {
                return std::string(buffer);
            }
        }
        std::snprintf(buffer, sizeof(buffer), "%.16e", value);
        return std::string(buffer);
    }
    for(int decimals = 0; decimals <= 340; ++decimals) {
        std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, value);
        if(std::strtod(buffer, nullptr) == value) {
            return std::string(buffer);
        }
    }
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return std::string(buffer);
}

/**
 * @brief Write a 3x3 rotation matrix row as YAML inline sequence.
 */
void writeRotationRow(std::ostringstream &oss, int indent, const Mat33 &R, int row, bool scientific) {
    oss << std::string(indent, ' ') << "- [" << formatNumber(R.m[row][0], scientific) << ", "
        << formatNumber(R.m[row][1], scientific) << ", " << formatNumber(R.m[row][2], scientific) << "]\n";
}

/**
 * @brief Quote a YAML scalar only when it cannot be written as a plain scalar.
 *
 * Identifiers such as cam_0 / IR_L / KB are emitted bare, matching the algorithm
 * team's hand-written params_cam.yaml. Values that would otherwise change
 * meaning stay quoted so the field is still a string on re-parse (the `name`
 * field is a string type): numeric-looking strings (a camera named "0"),
 * YAML 1.1 booleans/null, empty strings, and any string containing spaces or
 * other special characters.
 *
 * @param sourceQuoted  The value was written in double quotes in the source params_cam.yaml:
 *                      keep it quoted even where the plain form would be safe, so the generated
 *                      file follows the source's quoting (output fidelity). Never removes a quote
 *                      the plain-form safety rule above requires.
 */
/// Emit the unmodeled fields captured for ONE section, verbatim (raw source lines, indentation
/// included), so a newer calibration format reaches the generated file unchanged.
void writeExtraFields(std::ostringstream &oss, const CameraParams &cam, const std::string &section) {
    for(const auto &extra : cam.extra_fields) {
        if(extra.section != section || extra.text.empty()) {
            continue;
        }
        oss << extra.text << "\n";
    }
}

std::string yamlScalar(const std::string &s, bool sourceQuoted = false) {
    bool plain = !s.empty();
    for(size_t i = 0; plain && i < s.size(); ++i) {
        const unsigned char c          = static_cast<unsigned char>(s[i]);
        const bool          wordChar   = std::isalnum(c) != 0 || c == '_' || c == '-' || c == '.';
        // A leading digit, '-' or '.' could start a number, so keep those quoted.
        plain = wordChar && !(i == 0 && (std::isdigit(c) != 0 || c == '-' || c == '.'));
    }
    if(plain) {
        std::string lower = s;
        for(char &c : lower) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        static const char *const reserved[] = {"true", "false", "null", "yes", "no", "on", "off", "none", "nan", "inf"};
        for(const char *word : reserved) {
            if(lower == word) {
                plain = false;
                break;
            }
        }
    }
    if(plain && !sourceQuoted) {
        return s;
    }
    std::string quoted = "\"";
    for(char c : s) {
        if(c == '"' || c == '\\') {
            quoted += '\\';
        }
        quoted += c;
    }
    quoted += '"';
    return quoted;
}

/**
 * @brief Whether the source params_cam.yaml wrote this string field in double quotes.
 *
 * The parser records the quoted field names per camera (CameraParams::quoted_fields), so any
 * string field it models is covered without the writer knowing about that field: a new string
 * field only has to ask this helper for its own key.
 */
bool sourceQuotedField(const CameraParams &cam, const char *key) {
    for(const auto &field : cam.quoted_fields) {
        if(field == key) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Write a CameraParams to YAML.
 */
void writeCameraParams(std::ostringstream &oss, const CameraParams &cam, int indent) {
    std::string in(indent, ' ');
    std::string in2(indent + 2, ' ');
    std::string in4(indent + 4, ' ');

    oss << in << "- id: " << yamlScalar(cam.camera_id, sourceQuotedField(cam, "id")) << "\n";
    oss << in2 << "name: " << yamlScalar(cam.camera_name, sourceQuotedField(cam, "name")) << "\n";
    oss << in2 << "distortion_model: "
        << yamlScalar(cam.distortion.model, sourceQuotedField(cam, "distortion_model")) << "\n";
    oss << in2 << "image_width: " << cam.image_size.width << "\n";
    oss << in2 << "image_height: " << cam.image_size.height << "\n";

    // Intrinsics: shortest round-trip double, never a fixed decimal cut.
    oss << in2 << "intrinsics:\n";
    oss << in4 << "fx: " << formatNumber(cam.intrinsics.fx, styleBit(cam.reserved[0], 0)) << "\n";
    oss << in4 << "fy: " << formatNumber(cam.intrinsics.fy, styleBit(cam.reserved[0], 0)) << "\n";
    oss << in4 << "cx: " << formatNumber(cam.intrinsics.cx, styleBit(cam.reserved[0], 0)) << "\n";
    oss << in4 << "cy: " << formatNumber(cam.intrinsics.cy, styleBit(cam.reserved[0], 0)) << "\n";
    writeExtraFields(oss, cam, "intrinsics");

    // Distortion
    oss << in2 << "distortion:\n";
    oss << in4 << "k1: " << formatNumber(cam.distortion.k1, styleBit(cam.reserved[0], 1)) << "\n";
    oss << in4 << "k2: " << formatNumber(cam.distortion.k2, styleBit(cam.reserved[0], 1)) << "\n";
    oss << in4 << "k3: " << formatNumber(cam.distortion.k3, styleBit(cam.reserved[0], 1)) << "\n";
    oss << in4 << "k4: " << formatNumber(cam.distortion.k4, styleBit(cam.reserved[0], 1)) << "\n";
    oss << in4 << "k5: " << formatNumber(cam.distortion.k5, styleBit(cam.reserved[0], 1)) << "\n";
    oss << in4 << "k6: " << formatNumber(cam.distortion.k6, styleBit(cam.reserved[0], 1)) << "\n";
    oss << in4 << "p1: " << formatNumber(cam.distortion.p1, styleBit(cam.reserved[0], 1)) << "\n";
    oss << in4 << "p2: " << formatNumber(cam.distortion.p2, styleBit(cam.reserved[0], 1)) << "\n";
    writeExtraFields(oss, cam, "distortion");

    // Extrinsics
    oss << in2 << "extrinsics:\n";
    oss << in4 << "rotation:\n";
    writeRotationRow(oss, indent + 6, cam.extrinsics.rotation, 0, styleBit(cam.reserved[0], 2));
    writeRotationRow(oss, indent + 6, cam.extrinsics.rotation, 1, styleBit(cam.reserved[0], 2));
    writeRotationRow(oss, indent + 6, cam.extrinsics.rotation, 2, styleBit(cam.reserved[0], 2));
    oss << in4 << "translation: [" << formatNumber(cam.extrinsics.translation.x, styleBit(cam.reserved[0], 3)) << ", "
        << formatNumber(cam.extrinsics.translation.y, styleBit(cam.reserved[0], 3)) << ", " << formatNumber(cam.extrinsics.translation.z, styleBit(cam.reserved[0], 3)) << "]\n";
    writeExtraFields(oss, cam, "extrinsics");

    // Camera-item level unmodeled fields (e.g. `reproj_err_rmse`) keep the source's own lines.
    writeExtraFields(oss, cam, "");

    oss << in2 << "vcm_code: " << cam.vcm_code << "\n";
}

}  // anonymous namespace

std::string toYaml(const CameraParams &params) {
    std::ostringstream oss;
    oss << "cameras:\n";
    writeCameraParams(oss, params, 2);
    return oss.str();
}

std::string toYaml(const CalibrationData &data) {
    std::ostringstream oss;
    // The source file's leading verbatim prefix comes first: its comment block and, when it opens
    // with one, the whole `calibration_info` block (calibration record, never modeled). A blank
    // line then separates it from the camera section. `header_comment` holds both parts, so this
    // writer needs no knowledge of `calibration_info` at all.
    if(!data.header_comment.empty()) {
        oss << data.header_comment << "\n\n";
    }
    oss << "cameras:\n";
    for(const auto &cam : data.cameras) {
        writeCameraParams(oss, cam, 2);
        oss << "\n";
    }
    // Alternative parameter sets follow, each under the block key it was read from and in the
    // original order; every camera goes through the same writer, so the per-camera quoting
    // fidelity holds inside every block. A calibration without extra sets therefore writes only
    // its `cameras:` block.
    for(const auto &set : data.extra_model_sets) {
        oss << set.name << ":\n";
        for(const auto &cam : set.cameras) {
            writeCameraParams(oss, cam, 2);
            oss << "\n";
        }
    }
    // Non-camera content that FOLLOWED the last camera block in the source (e.g. `stereo_pairs`)
    // is written back after the cameras, so its position is preserved as well as its content.
    if(!data.trailer_comment.empty()) {
        oss << data.trailer_comment << "\n";
    }
    return oss.str();
}

bool saveYamlFile(const std::string &path, const CameraParams &params) {
    return writeTextFile(path, toYaml(params));
}

bool saveYamlFile(const std::string &path, const CalibrationData &data) {
    return writeTextFile(path, toYaml(data));
}

bool saveYamlFile(const std::string &path, const CameraImuParams &imu) {
    return writeTextFile(path, toYaml(imu));
}

/**
 * @brief Emit one cam0 field in its preserved source order.
 *
 * Known keys are rendered from the modeled struct fields; unknown entries are
 * raw "key: value" lines captured by the parser.
 */
static void writeCam0Field(std::ostringstream &oss, const CameraImuParams &imu, const std::string &entry) {
    if(entry == "T_cam_imu") {
        oss << "   T_cam_imu:\n";
        for(int r = 0; r < 3; ++r) {
            oss << "      - [" << formatNumber(imu.T_cam_imu.rotation.m[r][0], styleBit(imu.reserved[0], r * 4 + 0)) << ", "
                << formatNumber(imu.T_cam_imu.rotation.m[r][1], styleBit(imu.reserved[0], r * 4 + 1)) << ", "
                << formatNumber(imu.T_cam_imu.rotation.m[r][2], styleBit(imu.reserved[0], r * 4 + 2)) << ", ";
            if(r == 0) oss << formatNumber(imu.T_cam_imu.translation.x, styleBit(imu.reserved[0], 0 * 4 + 3)) << "]\n";
            else if(r == 1) oss << formatNumber(imu.T_cam_imu.translation.y, styleBit(imu.reserved[0], 1 * 4 + 3)) << "]\n";
            else oss << formatNumber(imu.T_cam_imu.translation.z, styleBit(imu.reserved[0], 2 * 4 + 3)) << "]\n";
        }
        oss << "      - [0.0, 0.0, 0.0, 1.0]\n";
    } else if(entry == "timeshift_cam_imu") {
        oss << "   timeshift_cam_imu: " << formatNumber(imu.timeshift_cam_imu, styleBit(imu.reserved[0], 12)) << "\n";
    } else if(entry == "intrinsics") {
        // params_imu.yaml order is [cx, cy, fx, fy] (OpenCV-style IMU format).
        oss << "   intrinsics: [" << formatNumber(imu.intrinsics.cx, styleBit(imu.reserved[0], 13)) << ", "
            << formatNumber(imu.intrinsics.cy, styleBit(imu.reserved[0], 13)) << ", " << formatNumber(imu.intrinsics.fx, styleBit(imu.reserved[0], 13)) << ", "
            << formatNumber(imu.intrinsics.fy, styleBit(imu.reserved[0], 13)) << "]\n";
    } else if(entry == "distortion_model") {
        oss << "   distortion_model: " << imu.distortion_model << "\n";
    } else if(entry == "distortion_coeffs") {
        oss << "   distortion_coeffs: [";
        for(size_t i = 0; i < imu.distortion_coeffs.size(); ++i) {
            if(i > 0) oss << ", ";
            oss << formatNumber(imu.distortion_coeffs[i], styleBit(imu.reserved[0], 14));
        }
        oss << "]\n";
    } else if(entry == "resolution") {
        oss << "   resolution: [" << imu.resolution.width << ", " << imu.resolution.height << "]\n";
    } else {
        // Non-modeled field preserved as-is (raw "key: value" line)
        oss << "   " << entry << "\n";
    }
}

std::string toYaml(const CameraImuParams &imu) {
    std::ostringstream oss;
    auto               writeCam0 = [&]() {
        // The master camera is always cam_0, so the block key is fixed.
        oss << "cam0:\n";
        if(imu.cam0_order.empty()) {
            // Programmatically-built data without a recorded source order: standard order
            writeCam0Field(oss, imu, "T_cam_imu");
            writeCam0Field(oss, imu, "timeshift_cam_imu");
            writeCam0Field(oss, imu, "intrinsics");
            writeCam0Field(oss, imu, "distortion_model");
            writeCam0Field(oss, imu, "distortion_coeffs");
            writeCam0Field(oss, imu, "resolution");
        } else {
            for(const auto &entry : imu.cam0_order) {
                writeCam0Field(oss, imu, entry);
            }
        }
    };
    auto writeImu0 = [&]() {
        oss << "imu0:\n";
        if(!imu.imu0_text.empty()) {
            oss << imu.imu0_text << "\n";
        }
    };
    auto writeGravity = [&]() {
        oss << "gravity: [";
        for(size_t i = 0; i < imu.gravity.size(); ++i) {
            if(i > 0) oss << ", ";
            oss << formatNumber(imu.gravity[i], styleBit(imu.reserved[0], 15));
        }
        oss << "]\n";
    };

    if(imu.block_order.empty()) {
        // Data built in code (no source): keep the historical cam0 / imu0 / gravity / extras layout.
        writeCam0();
        writeImu0();
        writeGravity();
        if(!imu.extra_blocks.empty()) {
            oss << "\n" << imu.extra_blocks << "\n";
        }
        return oss.str();
    }

    // Parsed data: emit the TOP-LEVEL blocks in the exact order the source file had them. This is
    // what keeps `calibration_info` at the head of a new-format params_imu.yaml instead of moving
    // it behind `gravity:`. Unmodeled blocks are already concatenated in capture order in
    // extra_blocks; consume them in that same order whenever the order list names a non-modeled
    // block. Unknown entries in block_order are treated as unmodeled blocks, so an older binary
    // parsing a newer layout cannot lose one.
    std::vector<std::string> extras;
    if(!imu.extra_blocks.empty()) {
        std::istringstream in(imu.extra_blocks);
        std::string        line;
        std::string        current;
        while(std::getline(in, line)) {
            if(!line.empty() && line[0] != ' ' && line[0] != '\t') {
                if(!current.empty()) {
                    extras.push_back(current);
                    current.clear();
                }
            }
            if(!current.empty()) {
                current += '\n';
            }
            current += line;
        }
        if(!current.empty()) {
            extras.push_back(current);
        }
    }

    bool wroteCam0 = false;
    bool wroteImu0 = false;
    bool wroteGravity = false;
    size_t nextExtra = 0;
    for(const auto &block : imu.block_order) {
        if(block == "cam0" && !wroteCam0) {
            writeCam0();
            wroteCam0 = true;
        } else if(block == "imu0" && !wroteImu0) {
            writeImu0();
            wroteImu0 = true;
        } else if(block == "gravity" && !wroteGravity) {
            writeGravity();
            wroteGravity = true;
        } else if(nextExtra < extras.size()) {
            oss << extras[nextExtra++] << "\n";
        }
    }
    // A handful of callers clear/keep block_order while editing modeled fields; never drop a
    // modeled block or a leftover unknown block.
    if(!wroteCam0) writeCam0();
    if(!wroteImu0) writeImu0();
    if(!wroteGravity && imu.gravity.size() == 3) writeGravity();
    for(; nextExtra < extras.size(); ++nextExtra) {
        oss << extras[nextExtra] << "\n";
    }
    return oss.str();
}


// ============================================================================
// Camera↔IMU time-shift migration (firmware timeline changed from EoF to F-Sync)
// ============================================================================

double applyImuTimeShiftCompat(double timeshiftCamImu, const ImuTimeShiftCompat &compat) {
    if(!compat.present) {
        return timeshiftCamImu;  // no migration declared: the value is passthrough data
    }
    if(std::fabs(timeshiftCamImu - compat.value) <= compat.range) {
        return timeshiftCamImu;  // already the new (F-Sync) scheme
    }
    // Old (EoF) scheme: the frame stamp moved EARLIER by the read-out time, so a camera-minus-IMU
    // offset gains that amount. The result lands inside the window, which is what makes a second
    // application a no-op (idempotent), so a caller that migrates twice cannot double-shift.
    return timeshiftCamImu + compat.readout_time;
}

namespace {

std::string trimCopy(const std::string &text) {
    const size_t first = text.find_first_not_of(" \t\r\n");
    if(first == std::string::npos) {
        return std::string();
    }
    const size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::string unquoteYamlScalar(const std::string &text) {
    std::string s = trimCopy(text);
    if(s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        s = s.substr(1, s.size() - 2);
    }
    const size_t hash = s.find(" #");  // inline comment after a plain scalar
    if(hash != std::string::npos) {
        s = trimCopy(s.substr(0, hash));
    }
    return s;
}


}  // namespace

ImuClockInfo readImuClockInfo(const CameraImuParams &imu) {
    ImuClockInfo info;

    // calibration_info.format_version: an unmodeled TOP-LEVEL block, kept verbatim in extra_blocks.
    {
        std::istringstream lines(imu.extra_blocks);
        std::string        line;
        bool               inCalibrationInfo = false;
        while(std::getline(lines, line)) {
            if(!line.empty() && line[0] != ' ' && line[0] != '\t') {
                inCalibrationInfo = trimCopy(line) == "calibration_info:";
                continue;
            }
            if(!inCalibrationInfo) {
                continue;
            }
            const std::string s = trimCopy(line);
            if(s.compare(0, 15, "format_version:") == 0) {
                info.formatVersion = unquoteYamlScalar(s.substr(15));
                break;
            }
        }
    }

    // imu0.update_rate: inside the passthrough imu0 block (cam0 may carry its own update_rate).
    {
        std::istringstream lines(imu.imu0_text);
        std::string        line;
        while(std::getline(lines, line)) {
            const std::string s = trimCopy(line);
            if(s.compare(0, 12, "update_rate:") != 0) {
                continue;
            }
            const std::string value = unquoteYamlScalar(s.substr(12));
            if(value.empty()) {
                continue;
            }
            char        *end  = nullptr;
            const double rate = std::strtod(value.c_str(), &end);
            if(end == value.c_str() || !std::isfinite(rate) || rate <= 0.0) {
                continue;
            }
            const int rounded = static_cast<int>(std::lround(rate));
            if(std::fabs(rate - rounded) <= 1e-6) {
                info.updateRate = rounded;
            }
            break;  // only the first update_rate inside imu0 matters
        }
    }

    return info;
}

namespace {

/// Render the device-wide exposure reference value used inside calibration_info.
std::string timestampReferenceValue(bool exposureCenterAligned) {
    return exposureCenterAligned ? "Mid-Exposure" : "End-Exposure";
}

/// Ensure the params_imu.yaml carries `Timestamp Reference` with the CURRENT device state.
///
/// The input calibration files always have an End-Exposure timeshift, even when an old production
/// batch carries a wrong `Mid-Exposure` string. The field is therefore never trusted as a state:
/// it is created when absent and overwritten with the state reported by convert_params.json.
/// Existing calibration_info / other fields / indentation are preserved; no format_version or other
/// field is invented. When calibration_info is missing, a block with only Timestamp Reference is
/// added at the head of the top-level block order.
void setImuTimestampReference(CameraImuParams &imu, bool exposureCenterAligned) {
    const std::string        value = timestampReferenceValue(exposureCenterAligned);
    std::vector<std::string> lines;
    {
        std::istringstream in(imu.extra_blocks);
        std::string        line;
        while(std::getline(in, line)) {
            lines.push_back(line);
        }
    }

    size_t calib = std::string::npos;
    for(size_t i = 0; i < lines.size(); ++i) {
        if(!lines[i].empty() && lines[i][0] != ' ' && lines[i][0] != '\t'
           && trimCopy(lines[i]) == "calibration_info:") {
            calib = i;
            break;
        }
    }

    if(calib == std::string::npos) {
        lines.insert(lines.begin(), "   Timestamp Reference: " + value);
        lines.insert(lines.begin(), "calibration_info:");
    } else {
        size_t end = calib + 1;
        while(end < lines.size() && (lines[end].empty() || lines[end][0] == ' ' || lines[end][0] == '\t')) {
            ++end;
        }

        size_t field = std::string::npos;
        for(size_t i = calib + 1; i < end; ++i) {
            if(trimCopy(lines[i]).compare(0, 20, "Timestamp Reference:") == 0) {
                field = i;
                break;
            }
        }

        std::string indent = "   ";
        for(size_t i = calib + 1; i < end; ++i) {
            if(!lines[i].empty()) {
                const size_t n = lines[i].find_first_not_of(" \t");
                if(n != std::string::npos) {
                    indent = lines[i].substr(0, n);
                }
                break;
            }
        }

        if(field != std::string::npos) {
            std::string       line   = lines[field];
            const size_t      colon  = line.find(':');
            const std::string current = colon == std::string::npos ? std::string()
                                                                    : trimCopy(line.substr(colon + 1));
            const char        quote  = (!current.empty() && (current.front() == '"' || current.front() == '\''))
                                           ? current.front()
                                           : '\0';
            const std::string replacement = quote == '\0' ? value : std::string(1, quote) + value + quote;
            const size_t      p = colon == std::string::npos ? std::string::npos
                                                               : line.find_first_not_of(" \t", colon + 1);
            if(colon == std::string::npos) {
                lines[field] = indent + "Timestamp Reference: " + replacement;
            } else if(p == std::string::npos) {
                lines[field] = line.substr(0, colon + 1) + " " + replacement;
            } else {
                lines[field] = line.substr(0, p) + replacement;
            }
        } else {
            size_t insert = end;
            for(size_t i = calib + 1; i < end; ++i) {
                if(trimCopy(lines[i]).compare(0, 9, "reserved:") == 0) {
                    insert = i;
                    break;
                }
            }
            lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(insert),
                         indent + "Timestamp Reference: " + value);
        }
    }

    std::ostringstream out;
    for(size_t i = 0; i < lines.size(); ++i) {
        if(i > 0) {
            out << "\n";
        }
        out << lines[i];
    }
    imu.extra_blocks = out.str();

    if(std::find(imu.block_order.begin(), imu.block_order.end(), "calibration_info") == imu.block_order.end()) {
        imu.block_order.insert(imu.block_order.begin(), "calibration_info");
    }
}

}  // namespace

double applyImuFrequencyCompensation(double timeshiftCamImu, const ImuTimeShiftCompat &compat,
                                     const ImuClockInfo &clock, bool exposureCenterAligned) {
    if(!exposureCenterAligned) {
        return timeshiftCamImu;  // End-Exposure: compensation is zero
    }
    if(!compat.hasCompensation()) {
        throw std::runtime_error("exposure_center_aligned is true but convert_config.json declares no "
                                 "imu_freq/compensate_value entries");
    }
    if(compat.imu_freq.size() != compat.compensate_value.size()) {
        throw std::runtime_error("imu_freq and compensate_value must have the same number of entries");
    }
    if(clock.updateRate <= 0) {
        throw std::runtime_error(
            "params_imu.yaml has no usable imu0.update_rate, so the imu_freq compensation cannot be applied");
    }
    for(size_t i = 0; i < compat.imu_freq.size(); ++i) {
        if(compat.imu_freq[i] == clock.updateRate) {
            return timeshiftCamImu + compat.compensate_value[i];
        }
    }
    throw std::runtime_error("params_imu.yaml imu0.update_rate " + std::to_string(clock.updateRate)
                             + " has no imu_freq/compensate_value entry in convert_config.json");
}

namespace {

/// Render @p value the way the source line rendered numbers: scientific when it used an exponent,
/// plain otherwise. Used only when the line's value actually changes.
///
/// The SHORTEST text that still parses back to exactly this double is chosen, so a 1 µs-quantized
/// offset reads as `2.926e-03` instead of `2.9260000000000002e-03`, while nothing loses a bit - which
/// is also what keeps the block byte-stable when the written file is fed in again.
std::string formatTimeValueLikeSource(const std::string &sourceNumber, double value) {
    const bool scientific = sourceNumber.find_first_of("eE") != std::string::npos;
    char       buffer[64];
    for(int digits = 1; digits < 17; ++digits) {
        if(scientific) {
            snprintf(buffer, sizeof(buffer), "%.*e", digits - 1, value);  // digits-1 == decimals
        } else {
            snprintf(buffer, sizeof(buffer), "%.*g", digits, value);  // digits == significant digits
        }
        if(std::strtod(buffer, nullptr) == value) {
            return std::string(buffer);
        }
    }
    snprintf(buffer, sizeof(buffer), scientific ? "%.16e" : "%.17g", value);
    return std::string(buffer);
}

/// The exact value the cam0 block carries. Both `timeshift_cam_imu` and `time_offset` are written
/// with a shortest-round-trip double, so the alignment target is the value itself (no 1 µs
/// quantization); the two keys then agree exactly and a re-fed file does not churn.
double writtenTimeShift(double value) {
    return value;
}

/**
 * @brief Align the `time_offset:` line of the `imu0` block with @p value.
 *
 * The imu0 block is verbatim passthrough, so only the numeric text after the colon is touched:
 * indentation, key spelling and every other line stay byte-identical. A line that already carries
 * exactly @p value (and a block without such a line) is returned unchanged, so an un-migrated or
 * already-migrated file does not churn.
 *
 * The SHALLOWEST `time_offset:` line wins: it is the direct child of `imu0`, which is the value the
 * calibration tool writes next to `cam0.timeshift_cam_imu`. A deeper key of the same name (should a
 * future file nest one under a sub-block) is left alone, so aligning the block's own offset can
 * never rewrite a sub-block's unrelated value.
 *
 * @param imu0Text  Raw imu0 block text as parsed (verbatim).
 * @param value     Value the line must carry, in seconds.
 * @return The block text, with that one value aligned when needed.
 */
std::string alignImuTimeOffset(const std::string &imu0Text, double value) {
    static const std::string kKey = "time_offset";

    std::vector<std::string> lines;
    {
        std::istringstream in(imu0Text);
        std::string        line;
        while(std::getline(in, line)) {
            lines.push_back(line);
        }
    }

    size_t targetLine   = std::string::npos;
    size_t targetIndent = std::string::npos;
    for(size_t i = 0; i < lines.size(); ++i) {
        const size_t keyStart = lines[i].find_first_not_of(" \t");
        if(keyStart == std::string::npos || lines[i].compare(keyStart, kKey.size(), kKey) != 0) {
            continue;
        }
        if(keyStart + kKey.size() >= lines[i].size() || lines[i][keyStart + kKey.size()] != ':') {
            continue;
        }
        if(keyStart < targetIndent) {  // strictly shallower: an equal-depth duplicate keeps the first
            targetLine   = i;
            targetIndent = keyStart;
        }
    }
    if(targetLine == std::string::npos) {
        return imu0Text;  // no such key: never invent one
    }

    const size_t      colon      = targetIndent + kKey.size();
    const std::string sourceText = lines[targetLine].substr(colon + 1);
    const char       *begin      = sourceText.c_str();
    char             *end        = nullptr;
    const double      current    = std::strtod(begin, &end);
    if(end == begin || current == value) {
        return imu0Text;  // unparsable source, or already correct: keep the source bytes
    }
    lines[targetLine] = lines[targetLine].substr(0, colon + 1) + " "
                        + formatTimeValueLikeSource(sourceText, value);

    std::ostringstream out;
    for(size_t i = 0; i < lines.size(); ++i) {
        if(i > 0) {
            out << "\n";
        }
        out << lines[i];
    }
    return out.str();
}

}  // anonymous namespace

CameraImuParams reoutputImuParams(const CameraImuParams &original, const CameraParams &newCam0,
                                  const ImageTransform &orientation, const ImuTimeShiftCompat &timeShiftCompat,
                                  bool exposureCenterAligned) {
    CameraImuParams result = original;

    // The camera block is always emitted as `cam0:` (the master camera is cam_0).

    // cam0 intrinsics and resolution follow the freshly computed cam0 parameters
    // so they stay consistent with params_cam.yaml.
    result.intrinsics = newCam0.intrinsics;
    result.resolution = newCam0.image_size;

    // T_cam_imu' = O_3d × T_cam_imu; only the orientation (rotate/mirror/flip)
    // of the mode matters — crop/scale are image-space and do not touch 3D extrinsics.
    // transformExtrinsics() builds O_3d (Rotate → Mirror → Flip) internally.
    ImageTransform orientationOnly;
    orientationOnly.rotate = orientation.rotate;
    orientationOnly.mirror = orientation.mirror;
    orientationOnly.flip   = orientation.flip;
    result.T_cam_imu = transformExtrinsics(original.T_cam_imu, orientationOnly);

    // Camera↔IMU time shift: re-express an old-scheme (EoF) value in the firmware's new (F-Sync)
    // scheme; a value already inside the declared window - and every file of a product that declares
    // no window - travels through unchanged. Then apply the per-IMU-rate compensation the config
    // declares (firmware changed how the delay is measured): only Mid-Exposure compensates; the
    // format_version no longer gates it.
    result.timeshift_cam_imu = applyImuTimeShiftCompat(original.timeshift_cam_imu, timeShiftCompat);
    result.timeshift_cam_imu = applyImuFrequencyCompensation(result.timeshift_cam_imu, timeShiftCompat,
                                                             readImuClockInfo(original),
                                                             exposureCenterAligned);
    setImuTimestampReference(result, exposureCenterAligned);

    // The calibration tool writes that same offset twice (`cam0.timeshift_cam_imu` and
    // `imu0.time_offset`, byte-identical in every shipped file), so a corrected camera offset next
    // to a verbatim imu0 block would leave the written file contradicting itself - and the consumers
    // that read `time_offset` (Kalibr-style IMU chains) would keep using the old scheme. Alignment
    // is unconditional for every re-output; it never invents the key and never touches the rest of
    // the block. It targets the exact value the cam0 block will show (shortest round-trip double).
    // Every re-output carries Timestamp Reference and must keep the two time keys consistent.
    result.imu0_text = alignImuTimeOffset(original.imu0_text, writtenTimeShift(result.timeshift_cam_imu));

    return result;
}

namespace {

/// The camera of @p config carrying this id, or nullptr when the config does not list it.
const CameraConfig *configCameraById(const ConvertConfig &config, const std::string &cameraId) {
    for(const auto &cam : config.cameras) {
        if(cam.id == cameraId) {
            return &cam;
        }
    }
    return nullptr;
}

/// The FIRST mode of @p camera whose output size is exactly (width x height), or nullptr: the same
/// by-size lookup every adaptation path uses (CamParamsAPI.cpp's findModeByOutputSize). The output
/// resolution is unique within one camera for any config validateConvertJson() accepts, so the
/// first match is THE match.
const CameraMode *modeByOutputSize(const CameraConfig &camera, int width, int height) {
    for(const auto &mode : camera.modes) {
        if(mode.output_size.width == width && mode.output_size.height == height) {
            return &mode;
        }
    }
    return nullptr;
}

}  // anonymous namespace

namespace {

/// ASCII lowercase, for comparing distortion-model names ("KB10" vs "kb10").
std::string lowerAscii(std::string s) {
    for(char &c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

/// The cameras of one parameter set: index 0 is `cameras`, 1.. are `cameras_ext1`, ...
const std::vector<CameraParams> &setCameras(const CalibrationData &calib, size_t index) {
    if(index == 0) {
        return calib.cameras;
    }
    return calib.extra_model_sets[index - 1].cameras;
}

/// The named camera inside one parameter set, or nullptr when the set does not carry it.
const CameraParams *setCamera(const CalibrationData &calib, size_t index, const std::string &cameraId) {
    const std::vector<CameraParams> &cameras = setCameras(calib, index);
    for(const CameraParams &camera : cameras) {
        if(camera.camera_id == cameraId) {
            return &camera;
        }
    }
    return nullptr;
}

/// Relative difference of one intrinsic entry, made scale-free so the ranking still holds when the
/// IMU block was written at a different resolution than the calibration.
double relativeDifference(double a, double b) {
    return std::fabs(a - b) / std::max(1.0, std::fabs(a));
}

/// Mean relative distance between two intrinsic sets (0 = identical).
double intrinsicDistance(const Intrinsics &a, const Intrinsics &b) {
    const double fx = relativeDifference(a.fx, b.fx);
    const double fy = relativeDifference(a.fy, b.fy);
    const double cx = relativeDifference(a.cx, b.cx);
    const double cy = relativeDifference(a.cy, b.cy);
    return (fx + fy + cx + cy) / 4.0;
}

}  // anonymous namespace

size_t selectModelSetForImu(const CalibrationData &calib, const CameraImuParams &imu, const std::string &masterCameraId) {
    const size_t setCount = 1 + calib.extra_model_sets.size();
    if(setCount <= 1) {
        return 0;  // single-set calibration: set 0 is the only answer
    }

    const std::string wantedModel = lowerAscii(imu.distortion_model);

    // One pass over the sets, optionally requiring the lens model to agree; returns the closest
    // intrinsics match, or setCount when no set carries the master camera.
    const auto closestSet = [&](bool requireModel) -> size_t {
        size_t bestIndex    = setCount;
        double bestDistance = 0.0;
        for(size_t i = 0; i < setCount; ++i) {
            const CameraParams *camera = setCamera(calib, i, masterCameraId);
            if(camera == nullptr) {
                continue;
            }
            if(requireModel && !wantedModel.empty() && lowerAscii(camera->distortion.model) != wantedModel) {
                continue;
            }
            const double distance = intrinsicDistance(camera->intrinsics, imu.intrinsics);
            if(bestIndex == setCount || distance < bestDistance) {
                bestIndex    = i;
                bestDistance = distance;
            }
        }
        return bestIndex;
    };

    // The block names a lens model: that is the strongest signal (it is what tells a KB set apart
    // from a kb10 set of the very same camera), and the intrinsics only break ties between sets
    // that share it. A model no set uses (or none at all) falls back to the closest intrinsics, so a
    // renamed model still lands on the right set instead of silently on set 0.
    const size_t byModel = closestSet(true);
    return byModel != setCount ? byModel : closestSet(false);
}
AdaptedDevice adaptDevice(const ConvertConfig &config, const CalibrationData &calib, const CameraImuParams &imu,
                          const CameraRuntimeStateConfig &runtimeStates, size_t modelSetIndex) {
    AdaptedDevice result;

    // 1. EVERY camera of the device, each at its own runtime resolution and temperature; every
    //    parameter set of the calibration is adapted the same way and travels under its own block
    //    name, so the result is a drop-in CalibrationData. adaptAllCameras() keeps its own
    //    all-or-nothing contract here: the library never invents a target resolution and never
    //    returns a half-adapted device.
    result.cameras = adaptAllCameras(config, calib, runtimeStates);

    // 2. The MASTER camera is always cam_0, and the config lists it first: params_imu.yaml is written
    //    by the calibration tool with the master camera as its camera block. There is no key to
    //    detect and nothing to correct.
    if(config.cameras.empty()) {
        // No camera at all: nothing to adapt an IMU block against. Hand the parsed file back.
        result.imu = imu;
        return result;
    }
    const std::string masterId = config.cameras.front().id;

    // 2b. Which parameter set does the params_imu.yaml block come from? Unless the caller pinned one,
    //     the block itself answers: it repeats the master camera's distortion model and intrinsics,
    //     so a calibration whose sets use different lens models (cameras = KB, cameras_ext1 = kb10)
    //     refreshes the block from the set it was written from instead of from set 0. "Cannot tell"
    //     keeps the legacy set 0.
    if(modelSetIndex == kModelSetAuto) {
        modelSetIndex = selectModelSetForImu(calib, imu, masterId);
        if(modelSetIndex >= 1 + result.cameras.extra_model_sets.size()) {
            modelSetIndex = 0;
        }
    }

    // 3. That camera's ADAPTED parameters, inside the chosen set. An index the adapted result does
    //    not offer degrades to set 0: the caller still gets a usable block instead of an exception.
    const std::vector<CameraParams> *setCameras = &result.cameras.cameras;
    if(modelSetIndex > 0 && modelSetIndex <= result.cameras.extra_model_sets.size()) {
        setCameras = &result.cameras.extra_model_sets[modelSetIndex - 1].cameras;
    }

    const CameraParams *masterParams = nullptr;
    for(const auto &cam : *setCameras) {
        if(cam.camera_id == masterId) {
            masterParams = &cam;
            break;
        }
    }
    if(masterParams == nullptr && !setCameras->empty()) {
        // The master camera is not in the chosen set: fall back to the set's first camera instead of
        // failing the IMU refresh.
        masterParams = &setCameras->front();
    }
    if(masterParams == nullptr) {
        result.imu = imu;  // nothing adapted to write with
        return result;
    }

    // 4. The mode the master camera was adapted at: its requested runtime size matched against its
    //    OWN modes, the same by-size rule adaptAllCameras() resolved it with. That mode's transform
    //    is the orientation the re-output applies to T_cam_imu; a camera without modes (which
    //    adaptAllCameras() cannot produce) leaves the identity transform.
    ImageTransform      modeTransform;
    const CameraConfig *targetConfig = configCameraById(config, masterParams->camera_id);
    if(targetConfig != nullptr) {
        const CameraRuntimeState *state = runtimeStates.find(masterParams->camera_id);
        const CameraMode         *mode =
            (state != nullptr) ? modeByOutputSize(*targetConfig, state->width, state->height) : nullptr;
        if(mode == nullptr && !targetConfig->modes.empty()) {
            mode = &targetConfig->modes.front();
        }
        if(mode != nullptr) {
            modeTransform = mode->transform;
        }
    }

    // 5. Re-output; imu0 / gravity / distortion pass through unchanged. The config's optional
    //    camera↔IMU time-shift window travels with it, so an already-shipped (EoF-stamped) camera
    //    ends up with the same offset as a new (F-Sync-stamped) one.
    result.imu = reoutputImuParams(imu, *masterParams, modeTransform, config.time_shift_compat,
                                    config.exposure_center_aligned);
    return result;
}

}  // namespace camadapt
