// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "../IDeviceComponent.hpp"

#include <libobsensor/h/ObTypes.h>

#include <vector>

namespace libobsensor {

constexpr int EGO_6W_PID      = 0x1213;
constexpr int EGO_SUITE6P_PID = 0x1217;

struct EGO6BImuSensorInfo {
    OBSensorType       sensorType;
    DeviceComponentId  componentId;
};

std::vector<EGO6BImuSensorInfo> getEGO6BImuSensorList(int pid);

}  // namespace libobsensor
