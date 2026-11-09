// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "libobsensor/h/ObTypes.h"

#include <cstddef>
#include <cstdint>

namespace libobsensor {

class Frame;

struct EGOSeiMetadata {
    bool     hasTimestampUs = false;
    uint64_t timestampUs    = 0;
    bool     hasFrameId     = false;
    uint64_t frameId        = 0;
    bool     hasExposureUs  = false;
    uint64_t exposureUs     = 0;
};

class EGOSeiMetadataParser {
public:
    // Parses EGO user_data_unregistered SEI from an Annex-B H.264/H.265 access unit.
    // The input data is never modified or copied.
    static bool parse(const uint8_t *data, size_t dataSize, OBFormat format, EGOSeiMetadata *metadata);
};

void applyEGOSeiMetadata(Frame &frame, const EGOSeiMetadata &metadata);

}  // namespace libobsensor
