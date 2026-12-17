#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "../device/protocol/Protocol.hpp"

namespace libobsensor {
namespace omnible_property {

// BLE supplies only the transport; reuse the SDK's hardware-protocol
// definitions instead of maintaining a second wire-format implementation.
constexpr uint16_t kRequestMagic           = HP_REQUEST_MAGIC;
constexpr uint16_t kGetProperty            = static_cast<uint16_t>(protocol::OPCODE_GET_PROPERTY);
constexpr uint16_t kSetProperty            = static_cast<uint16_t>(protocol::OPCODE_SET_PROPERTY);
constexpr uint16_t kGetStructureData       = static_cast<uint16_t>(protocol::OPCODE_GET_STRUCTURE_DATA);
constexpr uint16_t kSetStructureData       = static_cast<uint16_t>(protocol::OPCODE_SET_STRUCTURE_DATA);
constexpr size_t   kMaxTextBytes           = 480;
constexpr size_t   kMaxRecordingFileNameBytes = 64;
constexpr size_t   kTextLengthPrefixBytes  = sizeof(uint16_t);
constexpr size_t   kMaxStructuredDataBytes = kTextLengthPrefixBytes + kMaxTextBytes;

uint16_t readLe16(const uint8_t *data);
uint32_t readLe32(const uint8_t *data);
void     writeLe16(uint8_t *data, uint16_t value);
void     writeLe32(uint8_t *data, uint32_t value);

std::vector<uint8_t> buildRequest(uint16_t opcode, uint16_t requestId, uint32_t propertyId, const uint8_t *payload, size_t payloadSize);
bool                 isValidUtf8(const std::string &text);
bool                 buildTextPayload(const std::string &text, bool directory, std::vector<uint8_t> *payload, std::string *error);

}  // namespace omnible_property
}  // namespace libobsensor
