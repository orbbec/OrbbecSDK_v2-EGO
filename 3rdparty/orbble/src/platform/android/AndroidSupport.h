#pragma once

// Language level: C++11. Pure helpers shared by the Android backend and its
// offline checks. Nothing here links against JNI, so the value mapping can be
// tested on a host without an Android runtime.

#include "platform/BleError.h"
#include "platform/BleTypes.h"

#include <cstdint>
#include <string>
#include <vector>

namespace orb { namespace ble { namespace android_support {

std::string NormalizeUuid(const std::string& input);
std::string Uuid16ToString(std::uint16_t value);
std::string FormatAddress(const std::string& input);
ErrorCode MapGattStatus(int status);
bool DecodeServicesPayload(const std::string& payload, std::vector<ServiceInfo>* services);
bool HasProperty(std::uint8_t properties, std::uint8_t flag);

} } }  // namespace orb::ble::android_support