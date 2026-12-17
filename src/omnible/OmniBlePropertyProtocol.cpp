#include "OmniBlePropertyProtocol.hpp"

#include <cstring>
#include <stdexcept>

namespace libobsensor {
namespace omnible_property {

uint16_t readLe16(const uint8_t *data) {
    return static_cast<uint16_t>(data[0]) | static_cast<uint16_t>(data[1] << 8);
}

uint32_t readLe32(const uint8_t *data) {
    return static_cast<uint32_t>(readLe16(data)) | (static_cast<uint32_t>(readLe16(data + 2)) << 16);
}

void writeLe16(uint8_t *data, uint16_t value) {
    data[0] = static_cast<uint8_t>(value);
    data[1] = static_cast<uint8_t>(value >> 8);
}

void writeLe32(uint8_t *data, uint32_t value) {
    writeLe16(data, static_cast<uint16_t>(value));
    writeLe16(data + 2, static_cast<uint16_t>(value >> 16));
}

std::vector<uint8_t> buildRequest(uint16_t opcode, uint16_t requestId, uint32_t propertyId, const uint8_t *payload, size_t payloadSize) {
    if(payload == nullptr && payloadSize != 0) {
        throw std::invalid_argument("Property payload is null.");
    }
    if(payloadSize > std::numeric_limits<size_t>::max() - 4u) {
        throw std::invalid_argument("Property request is too large.");
    }
    // Protocol::ReqHeader::sizeInHalfWords describes the request body after
    // the common header (property ID plus payload), not the complete BLE
    // frame. This matches the existing SDK request builders, e.g. a GET
    // property request has sizeInHalfWords == 2 for its 4-byte property ID.
    const size_t bodySize  = 4 + payloadSize;
    const size_t frameSize = 8 + ((bodySize + 1u) & ~size_t(1u));
    if(frameSize > std::numeric_limits<uint16_t>::max() || ((bodySize + 1u) / 2u) > std::numeric_limits<uint16_t>::max()) {
        throw std::invalid_argument("Property request is too large.");
    }
    std::vector<uint8_t> frame(frameSize, 0);
    protocol::ReqHeader *header = reinterpret_cast<protocol::ReqHeader *>(frame.data());
    header->magic               = kRequestMagic;
    header->sizeInHalfWords     = static_cast<uint16_t>((bodySize + 1u) / 2u);
    header->opcode              = opcode;
    header->requestId           = requestId;
    writeLe32(frame.data() + sizeof(protocol::ReqHeader), propertyId);
    if(payloadSize != 0) {
        std::memcpy(frame.data() + 12, payload, payloadSize);
    }
    return frame;
}

bool isValidUtf8(const std::string &text) {
    for(size_t i = 0; i < text.size();) {
        const uint8_t first   = static_cast<uint8_t>(text[i]);
        size_t        length  = 0;
        uint32_t      value   = 0;
        uint32_t      minimum = 0;
        if(first <= 0x7F) {
            ++i;
            continue;
        }
        if((first & 0xE0) == 0xC0) {
            length  = 2;
            value   = first & 0x1F;
            minimum = 0x80;
        }
        else if((first & 0xF0) == 0xE0) {
            length  = 3;
            value   = first & 0x0F;
            minimum = 0x800;
        }
        else if((first & 0xF8) == 0xF0) {
            length  = 4;
            value   = first & 0x07;
            minimum = 0x10000;
        }
        else
            return false;
        if(i + length > text.size())
            return false;
        for(size_t j = 1; j < length; ++j) {
            const uint8_t next = static_cast<uint8_t>(text[i + j]);
            if((next & 0xC0) != 0x80)
                return false;
            value = (value << 6) | (next & 0x3F);
        }
        if(value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF))
            return false;
        i += length;
    }
    return true;
}

bool buildTextPayload(const std::string &text, bool directory, std::vector<uint8_t> *payload, std::string *error) {
    if(payload == nullptr) {
        if(error)
            *error = "Recording payload output is null.";
        return false;
    }
    // An empty file name asks the firmware to restore its default name. An
    // empty directory remains invalid because it has no meaningful target.
    const size_t maxBytes = directory ? kMaxTextBytes : kMaxRecordingFileNameBytes;
    if((directory && text.empty()) || text.size() > maxBytes || !isValidUtf8(text)) {
        if(error)
            *error = directory ? "Recording directory must be non-empty, valid UTF-8, and no more than 480 bytes."
                               : "Recording file name must be valid UTF-8 and no more than 64 bytes.";
        return false;
    }
    for(size_t i = 0; i < text.size(); ++i) {
        const uint8_t value = static_cast<uint8_t>(text[i]);
        if(value == 0 || value < 0x20 || value == 0x7F || value == '\\' || (!directory && value == '/')) {
            if(error)
                *error = "Recording text contains a control character or invalid path separator.";
            return false;
        }
        if(value == 0xC2 && i + 1 < text.size()) {
            const uint8_t next = static_cast<uint8_t>(text[i + 1]);
            if(next >= 0x80 && next <= 0x9F) {
                if(error)
                    *error = "Recording text contains a control character.";
                return false;
            }
        }
    }
    if(directory) {
        size_t start = text[0] == '/' ? 1 : 0;
        while(start < text.size()) {
            const size_t slash = text.find('/', start);
            const size_t end   = slash == std::string::npos ? text.size() : slash;
            if(end == start || end - start > 255 || text.substr(start, end - start) == "." || text.substr(start, end - start) == "..") {
                if(error)
                    *error = "Recording directory contains an invalid path segment.";
                return false;
            }
            if(slash == std::string::npos)
                break;
            start = slash + 1;
        }
    }
    else if(text == "." || text == "..") {
        if(error)
            *error = "Recording file name is invalid.";
        return false;
    }
    payload->assign(kTextLengthPrefixBytes + text.size(), 0);
    writeLe16(payload->data(), static_cast<uint16_t>(text.size()));
    std::memcpy(payload->data() + 2, text.data(), text.size());
    return true;
}

}  // namespace omnible_property
}  // namespace libobsensor
