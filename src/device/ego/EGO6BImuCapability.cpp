// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "EGO6BImuCapability.hpp"

namespace libobsensor {

EGO6BImuCapability getEGO6BImuCapability(int pid) {
    EGO6BImuCapability capability = {
        {
        { OB_SENSOR_ACCEL_LEFT, OB_DEV_COMPONENT_ACCEL_LEFT_SENSOR },
        { OB_SENSOR_GYRO_LEFT, OB_DEV_COMPONENT_GYRO_LEFT_SENSOR },
        },
        false,
    };

    switch(pid) {
    // EGO-6W has left and right IMUs.
    case EGO_6W_PID:
        capability.sensors.push_back({ OB_SENSOR_ACCEL_RIGHT, OB_DEV_COMPONENT_ACCEL_RIGHT_SENSOR });
        capability.sensors.push_back({ OB_SENSOR_GYRO_RIGHT, OB_DEV_COMPONENT_GYRO_RIGHT_SENSOR });
        capability.hasMagnetometer = true;
        break;

    // EGO Suite6P exposes the left IMU only and has no magnetometer.
    case EGO_SUITE6P_PID:
    default:
        break;
    }

    return capability;
}

}  // namespace libobsensor
