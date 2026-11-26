// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "EGOSeiMetadataParser.hpp"

#include "frame/Frame.hpp"
#include "logger/LoggerInterval.hpp"

#include <atomic>
#include <climits>
#include <cstring>
#include <limits>

namespace libobsensor {
namespace {

constexpr size_t kEgoSeiUuidSize = 16;
// The trailing comma belongs to the 16-byte UUID; the string terminator does not.
constexpr char kEgoSeiUuids[][kEgoSeiUuidSize + 1] = {
    "EGO0000000000_L,",
    "EGO0000000000_R,",
    "EGO-4B000000_0L,",
    "EGO-4B000000_0R,",
    "EGO-4B000000_LS,",
    "EGO-4B000000_RS,",
    "EGO-D3B000000_L,",
    "EGO-D3B000000_R,",
    "EGO-D3B000000_U,",
    "EGO-D3B000000_D,",
};
constexpr size_t kEgoSeiUuidCount = sizeof(kEgoSeiUuids) / sizeof(kEgoSeiUuids[0]);
static_assert(kEgoSeiUuidCount <= 32, "UUID log mask supports at most 32 UUIDs");
constexpr size_t  kMaxSeiPayloadSize = 1024;

bool isEgoSeiUuid(const uint8_t *uuid, size_t uuidIndex) {
    // Keep the known UUIDs explicit, but also accept model-specific EGO UUIDs.
    // EGODepth/EC130/UMI firmware can use a different camera suffix while
    // retaining the EGO UUID namespace and the same key/value payload.
    return uuidIndex < kEgoSeiUuidCount || (uuid[0] == 'E' && uuid[1] == 'G' && uuid[2] == 'O');
}

void logSeiUuid(const uint8_t *uuid, size_t uuidIndex, size_t payloadSize, bool matched) {
    if(matched) {
        // Log each supported UUID once per process, including when streams run concurrently.
        static std::atomic<uint32_t> loggedUuids{ 0 };
        const uint32_t mask = uint32_t{ 1 } << uuidIndex;
        if((loggedUuids.load(std::memory_order_relaxed) & mask) != 0
           || (loggedUuids.fetch_or(mask, std::memory_order_relaxed) & mask) != 0) {
            return;
        }
    }
    char ascii[kEgoSeiUuidSize + 1] = {};
    char hex[kEgoSeiUuidSize * 3]   = {};
    constexpr char digits[] = "0123456789ABCDEF";
    for(size_t i = 0; i < kEgoSeiUuidSize; ++i) {
        ascii[i] = uuid[i] >= 0x20 && uuid[i] <= 0x7e ? static_cast<char>(uuid[i]) : '.';
        hex[i * 3]     = digits[uuid[i] >> 4];
        hex[i * 3 + 1] = digits[uuid[i] & 0x0f];
        if(i + 1 < kEgoSeiUuidSize) {
            hex[i * 3 + 2] = ' ';
        }
    }
    if(matched) {
        LOG_INFO("EGO SEI UUID: ascii='{}', hex=[{}], matched=true, payloadBytes={}", ascii, hex, payloadSize);
    }
    else {
        const auto tag = std::string("EGO.SEI.UUID:") + hex;
        LOG_INTVL(tag, DEF_MIN_LOG_INTVL, spdlog::level::warn,
                  "EGO SEI UUID: ascii='{}', hex=[{}], matched=false, payloadBytes={}", ascii, hex, payloadSize);
    }
}

class RbspReader {
public:
    RbspReader(const uint8_t *data, size_t size) : current_(data), end_(data + size) {}

    bool read(uint8_t *value) {
        while(current_ < end_) {
            const auto byte = *current_++;
            if(zeroCount_ >= 2 && byte == 0x03) {
                zeroCount_ = 0;
                continue;
            }
            zeroCount_ = byte == 0 ? zeroCount_ + 1 : 0;
            *value = byte;
            return true;
        }
        return false;
    }

private:
    const uint8_t *current_;
    const uint8_t *end_;
    uint32_t       zeroCount_ = 0;
};

bool readSeiValue(RbspReader &reader, size_t *value) {
    size_t result = 0;
    uint8_t byte = 0;
    do {
        if(!reader.read(&byte) || result > (std::numeric_limits<size_t>::max)() - byte) {
            return false;
        }
        result += byte;
    } while(byte == 0xff);
    *value = result;
    return true;
}

bool skipBytes(RbspReader &reader, size_t count) {
    uint8_t value = 0;
    while(count-- != 0) {
        if(!reader.read(&value)) {
            return false;
        }
    }
    return true;
}

bool parseUint64(const char *data, size_t size, uint64_t *value) {
    if(size == 0) {
        return false;
    }
    uint64_t result = 0;
    for(size_t i = 0; i < size; ++i) {
        if(data[i] < '0' || data[i] > '9') {
            return false;
        }
        const auto digit = static_cast<uint64_t>(data[i] - '0');
        if(result > (UINT64_MAX - digit) / 10) {
            return false;
        }
        result = result * 10 + digit;
    }
    *value = result;
    return true;
}

void applyField(const char *key, size_t keySize, const char *value, size_t valueSize, EGOSeiMetadata *metadata) {
    uint64_t parsedValue = 0;
    if(!parseUint64(value, valueSize, &parsedValue)) {
        return;
    }
    if(keySize == sizeof("timestamp_us") - 1 && std::memcmp(key, "timestamp_us", keySize) == 0) {
        metadata->hasTimestampUs = true;
        metadata->timestampUs    = parsedValue;
    }
    else if(keySize == sizeof("frameId") - 1 && std::memcmp(key, "frameId", keySize) == 0) {
        metadata->hasFrameId = true;
        metadata->frameId    = parsedValue;
    }
    else if(keySize == sizeof("exposure_us") - 1 && std::memcmp(key, "exposure_us", keySize) == 0) {
        metadata->hasExposureUs = true;
        metadata->exposureUs    = parsedValue;
    }
}

bool parseEgoPayload(RbspReader &reader, size_t payloadSize, EGOSeiMetadata *metadata) {
    if(payloadSize < kEgoSeiUuidSize || payloadSize > kMaxSeiPayloadSize) {
        skipBytes(reader, payloadSize);
        return false;
    }

    uint8_t uuid[kEgoSeiUuidSize] = {};
    for(size_t i = 0; i < kEgoSeiUuidSize; ++i) {
        if(!reader.read(&uuid[i])) {
            return false;
        }
    }
    size_t uuidIndex = 0;
    for(; uuidIndex < kEgoSeiUuidCount; ++uuidIndex) {
        if(std::memcmp(uuid, kEgoSeiUuids[uuidIndex], kEgoSeiUuidSize) == 0) {
            break;
        }
    }
    const bool matched = isEgoSeiUuid(uuid, uuidIndex);
    logSeiUuid(uuid, uuidIndex, payloadSize, matched);
    if(!matched) {
        skipBytes(reader, payloadSize - kEgoSeiUuidSize);
        return false;
    }
    // Commit fields only after the entire payload has been read successfully.
    auto parsedMetadata = *metadata;
    uint8_t byte = 0;
    char   key[32]   = {};
    char   value[32] = {};
    size_t keySize   = 0;
    size_t valueSize = 0;
    bool   readingValue = false;

    for(size_t i = kEgoSeiUuidSize; i < payloadSize; ++i) {
        if(!reader.read(&byte)) {
            return false;
        }
        if(byte == ',' || byte == '\r' || byte == '\n') {
            if(readingValue) {
                applyField(key, keySize, value, valueSize, &parsedMetadata);
            }
            keySize = valueSize = 0;
            readingValue = false;
            continue;
        }
        if(byte == '=' && !readingValue) {
            readingValue = true;
            continue;
        }
        if(readingValue) {
            if(valueSize < sizeof(value)) {
                value[valueSize++] = static_cast<char>(byte);
            }
        }
        else if(keySize < sizeof(key)) {
            key[keySize++] = static_cast<char>(byte);
        }
    }
    if(readingValue) {
        applyField(key, keySize, value, valueSize, &parsedMetadata);
    }
    *metadata = parsedMetadata;
    return true;
}

bool isStartCode(const uint8_t *data, size_t size, size_t offset, size_t *length) {
    if(offset + 3 <= size && data[offset] == 0 && data[offset + 1] == 0 && data[offset + 2] == 1) {
        *length = 3;
        return true;
    }
    if(offset + 4 <= size && data[offset] == 0 && data[offset + 1] == 0 && data[offset + 2] == 0 && data[offset + 3] == 1) {
        *length = 4;
        return true;
    }
    return false;
}

size_t findStartCode(const uint8_t *data, size_t size, size_t offset, size_t *length) {
    while(offset < size) {
        if(isStartCode(data, size, offset, length)) {
            return offset;
        }
        ++offset;
    }
    return size;
}

bool parseSeiNal(const uint8_t *data, size_t size, size_t nalHeaderSize, EGOSeiMetadata *metadata) {
    if(size <= nalHeaderSize) {
        return false;
    }
    RbspReader reader(data + nalHeaderSize, size - nalHeaderSize);
    bool       found = false;
    while(true) {
        size_t payloadType = 0;
        size_t payloadSize = 0;
        if(!readSeiValue(reader, &payloadType) || !readSeiValue(reader, &payloadSize)) {
            break;
        }
        if(payloadSize > kMaxSeiPayloadSize) {
            if(!skipBytes(reader, payloadSize)) {
                break;
            }
            continue;
        }
        if(payloadType == 5) {
            found = parseEgoPayload(reader, payloadSize, metadata) || found;
        }
        else if(!skipBytes(reader, payloadSize)) {
            break;
        }
    }
    return found;
}

}  // namespace

bool EGOSeiMetadataParser::parse(const uint8_t *data, size_t dataSize, OBFormat format, EGOSeiMetadata *metadata) {
    if(data == nullptr || metadata == nullptr || (format != OB_FORMAT_H264 && format != OB_FORMAT_H265 && format != OB_FORMAT_HEVC)) {
        return false;
    }
    *metadata = EGOSeiMetadata{};
    bool   found = false;
    size_t startCodeLength = 0;
    size_t nalStart = findStartCode(data, dataSize, 0, &startCodeLength);
    while(nalStart < dataSize) {
        const size_t payloadStart = nalStart + startCodeLength;
        size_t       nextStartCodeLength = 0;
        const size_t nextNalStart = findStartCode(data, dataSize, payloadStart, &nextStartCodeLength);
        const size_t nalSize = nextNalStart - payloadStart;

        if(format == OB_FORMAT_H264 && nalSize >= 1 && (data[payloadStart] & 0x1f) == 6) {
            found = parseSeiNal(data + payloadStart, nalSize, 1, metadata) || found;
        }
        else if((format == OB_FORMAT_H265 || format == OB_FORMAT_HEVC) && nalSize >= 2) {
            const auto nalType = static_cast<uint8_t>((data[payloadStart] >> 1) & 0x3f);
            if(nalType == 39 || nalType == 40) {
                found = parseSeiNal(data + payloadStart, nalSize, 2, metadata) || found;
            }
        }

        nalStart = nextNalStart;
        startCodeLength = nextStartCodeLength;
    }
    return found;
}

void applyEGOSeiMetadata(Frame &frame, const EGOSeiMetadata &metadata) {
    if(metadata.hasTimestampUs && metadata.timestampUs <= static_cast<uint64_t>(INT64_MAX)) {
        frame.setDerivedMetadataValue(OB_FRAME_METADATA_TYPE_TIMESTAMP, static_cast<int64_t>(metadata.timestampUs));
    }
    if(metadata.hasFrameId && metadata.frameId <= static_cast<uint64_t>(INT64_MAX)) {
        frame.setDerivedMetadataValue(OB_FRAME_METADATA_TYPE_FRAME_NUMBER, static_cast<int64_t>(metadata.frameId));
    }
    if(metadata.hasExposureUs && metadata.exposureUs <= static_cast<uint64_t>(INT64_MAX)) {
        frame.setDerivedMetadataValue(OB_FRAME_METADATA_TYPE_EXPOSURE, static_cast<int64_t>(metadata.exposureUs));
    }
}

}  // namespace libobsensor
