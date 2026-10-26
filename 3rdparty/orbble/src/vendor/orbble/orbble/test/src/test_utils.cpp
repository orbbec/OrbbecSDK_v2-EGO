#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <iostream>

#include <orbble/Utils.h>

TEST(Utils, GetOS) {
    switch (OrbBle::get_operating_system()) {
        case OrbBle::OperatingSystem::WINDOWS:
            std::cout << "Windows" << std::endl;
            break;
        case OrbBle::OperatingSystem::LINUX:
            std::cout << "Linux" << std::endl;
            break;
        case OrbBle::OperatingSystem::MACOS:
            std::cout << "MacOS" << std::endl;
            break;
    }
}

TEST(Utils, GetOrbBleVersion) {
    std::cout << "OrbBle version: " << OrbBle::get_orbble_version() << std::endl;
}