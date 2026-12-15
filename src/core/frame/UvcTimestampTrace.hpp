// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include <array>
#include <cstdint>
#include <memory>

namespace libobsensor {

// EGO UVC timestamps are currently in the epoch-microsecond range.  Keep the
// upper bound only for the EGO-specific trace path; non-EGO devices do not use
// this validation.
constexpr uint64_t kMaxEgoTimestampUsec = 10000000000000000ULL;

struct UvcHeaderPacket {
    uint32_t transfer = 0;
    uint32_t requested = 0;
    uint32_t actual = 0;
    uint32_t assemblySequence = 0;
    uint8_t previousFid = 0;
    uint8_t prefixSize = 0;
    std::array<uint8_t, 16> prefix{};
};

struct UvcTimestampTraceStream {
    uint64_t id = 0;
    uint64_t previousTimestamp = 0;
    bool hasPreviousTimestamp = false;
    unsigned int headerReports = 0;
    unsigned int rangeReports = 0;
    unsigned int orderReports = 0;
    bool rangeLimitReported = false;
    bool orderLimitReported = false;
};

// A snapshot owned by the frame, so it survives the VideoSensor queue and
// cannot be overwritten by reuse of the libuvc assembly slot.
struct UvcTimestampTrace {
    std::shared_ptr<UvcTimestampTraceStream> stream;
    UvcHeaderPacket cached;
    UvcHeaderPacket lastInvalid;
    uint32_t uvcSequence = 0;
    uint32_t publishTransfer = 0;
    uint32_t headerBytes = 0;
    uint32_t copiedHeaderBytes = 0;
    uint32_t appendedMetadataBytes = 0;
    uint64_t captureWallUs = 0;
    uint8_t publishFlags = 0;
    bool publishedByFid = false;
    bool calculated = false;
    uint32_t pts = 0;
    uint32_t scr = 0;
    uint64_t rawTimestamp = 0;
    uint64_t clockHz = 0;
    double convertedDoubleUs = 0;
    uint64_t calculatedUs = 0;
    // 0 = invalid, 1 = SEI, 2 = UVC SCR/PTS.
    uint8_t timestampSource = 0;
};

}  // namespace libobsensor
