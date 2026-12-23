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

struct EGO6BImuCapability {
    std::vector<EGO6BImuSensorInfo> sensors;
    bool                             hasMagnetometer;
};

EGO6BImuCapability getEGO6BImuCapability(int pid);

inline std::vector<EGO6BImuSensorInfo> getEGO6BImuSensorList(int pid) {
    return getEGO6BImuCapability(pid).sensors;
}

}  // namespace libobsensor
