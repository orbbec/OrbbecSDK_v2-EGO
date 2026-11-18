#ifndef OMNIBLE_BLE_PROTOCOL_CODEC_H_
#define OMNIBLE_BLE_PROTOCOL_CODEC_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace OmniBle {
namespace Protocol {

struct DecodedResponse {
    uint16_t opcode = 0;
    uint16_t request_id = 0;
    uint16_t error_code = 0;
    std::vector<uint8_t> payload;
};

std::vector<uint8_t> BuildRequestFrame(uint16_t opcode, uint16_t request_id,
                                       const uint8_t* payload, size_t payload_size);

bool DecodeResponseFrame(const uint8_t* data, size_t size, DecodedResponse* out_response,
                         std::string* error_message);

uint16_t ComputeCrc16(const uint8_t* data, size_t size);

}  // namespace Protocol
}  // namespace OmniBle

#endif
