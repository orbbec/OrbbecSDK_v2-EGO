#include "BleProtocolCodec.h"

#include <cstring>

namespace OmniBle {
namespace Protocol {
namespace {

constexpr uint16_t kRequestMagic = 0x4D47;
constexpr uint16_t kResponseMagic = 0x4252;
constexpr size_t kRequestHeaderSize = 10;
constexpr size_t kResponseHeaderSize = 12;

void WriteLe16(uint8_t* output, uint16_t value) {
    output[0] = static_cast<uint8_t>(value & 0xFFu);
    output[1] = static_cast<uint8_t>((value >> 8) & 0xFFu);
}

uint16_t ReadLe16(const uint8_t* input) {
    return static_cast<uint16_t>(input[0]) |
           static_cast<uint16_t>(static_cast<uint16_t>(input[1]) << 8);
}

}  // namespace

uint16_t ComputeCrc16(const uint8_t* data, size_t size) {
    uint16_t crc = 0xFFFFu;
    for (size_t index = 0; index < size; ++index) {
        crc ^= static_cast<uint16_t>(data[index]);
        for (int bit = 0; bit < 8; ++bit) {
            if ((crc & 0x0001u) != 0u) {
                crc = static_cast<uint16_t>((crc >> 1) ^ 0xA001u);
            } else {
                crc = static_cast<uint16_t>(crc >> 1);
            }
        }
    }
    return crc;
}

std::vector<uint8_t> BuildRequestFrame(uint16_t opcode, uint16_t request_id,
                                       const uint8_t* payload, size_t payload_size) {
    std::vector<uint8_t> frame(kRequestHeaderSize + payload_size, 0);

    WriteLe16(frame.data() + 0, kRequestMagic);
    WriteLe16(frame.data() + 2, static_cast<uint16_t>(frame.size()));
    WriteLe16(frame.data() + 4, opcode);
    WriteLe16(frame.data() + 6, request_id);
    WriteLe16(frame.data() + 8, ComputeCrc16(payload, payload_size));

    if (payload_size > 0) {
        std::memcpy(frame.data() + kRequestHeaderSize, payload, payload_size);
    }

    return frame;
}

bool DecodeResponseFrame(const uint8_t* data, size_t size, DecodedResponse* out_response,
                         std::string* error_message) {
    if (out_response == nullptr) {
        if (error_message != nullptr) {
            *error_message = "Internal error: output response pointer must not be null.";
        }
        return false;
    }

    if (data == nullptr || size < kResponseHeaderSize) {
        if (error_message != nullptr) {
            *error_message = "Protocol response is shorter than the 12-byte response header.";
        }
        return false;
    }

    const uint16_t magic = ReadLe16(data + 0);
    if (magic != kResponseMagic) {
        if (error_message != nullptr) {
            *error_message = "Protocol response magic does not match 0x4252.";
        }
        return false;
    }

    const uint16_t length = ReadLe16(data + 2);
    if (length < kResponseHeaderSize || length > size) {
        if (error_message != nullptr) {
            *error_message = "Protocol response length field is invalid.";
        }
        return false;
    }

    const uint16_t opcode = ReadLe16(data + 4);
    const uint16_t request_id = ReadLe16(data + 6);
    const uint16_t error_code = ReadLe16(data + 8);
    const uint16_t expected_crc = ReadLe16(data + 10);

    const size_t payload_size = static_cast<size_t>(length) - kResponseHeaderSize;
    const uint8_t* payload = data + kResponseHeaderSize;
    const uint16_t actual_crc = ComputeCrc16(payload, payload_size);
    if (expected_crc != actual_crc) {
        if (error_message != nullptr) {
            *error_message = "Protocol response CRC-16 check failed.";
        }
        return false;
    }

    out_response->opcode = opcode;
    out_response->request_id = request_id;
    out_response->error_code = error_code;
    out_response->payload.assign(payload, payload + payload_size);
    return true;
}

}  // namespace Protocol
}  // namespace OmniBle
