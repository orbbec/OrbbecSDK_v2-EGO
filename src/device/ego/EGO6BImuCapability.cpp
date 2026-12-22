// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "EGO6BImuCapability.hpp"

namespace libobsensor {

std::vector<EGO6BImuSensorInfo> getEGO6BImuSensorList(int pid) {
    std::vector<EGO6BImuSensorInfo> sensors = {
        { OB_SENSOR_ACCEL_LEFT, OB_DEV_COMPONENT_ACCEL_LEFT_SENSOR },
        { OB_SENSOR_GYRO_LEFT, OB_DEV_COMPONENT_GYRO_LEFT_SENSOR },
    };

    switch(pid) {
    // EGO-6W has left and right IMUs.
    case EGO_6W_PID:
        sensors.push_back({ OB_SENSOR_ACCEL_RIGHT, OB_DEV_COMPONENT_ACCEL_RIGHT_SENSOR });
        sensors.push_back({ OB_SENSOR_GYRO_RIGHT, OB_DEV_COMPONENT_GYRO_RIGHT_SENSOR });
        break;

    // EGO Suite6P exposes the left IMU only.
    case EGO_SUITE6P_PID:
    default:
        break;
    }

    return sensors;
}

}  // namespace libobsensor
