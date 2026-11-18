#pragma once

// Language level: C++11. Pure helpers used by the Android backend.
// Nothing here links against JNI.

#include "platform/BleError.h"
#include "platform/BleTypes.h"

#include <cstdint>
#include <string>
#include <vector>

namespace omnible { namespace ble { namespace android_support {

std::string NormalizeUuid(const std::string& input);
std::string Uuid16ToString(std::uint16_t value);
std::string FormatAddress(const std::string& input);
ErrorCode MapGattStatus(int status);
bool DecodeServicesPayload(const std::string& payload, std::vector<ServiceInfo>* services);
bool HasProperty(std::uint8_t properties, std::uint8_t flag);

} } }  // namespace omnible::ble::android_support
