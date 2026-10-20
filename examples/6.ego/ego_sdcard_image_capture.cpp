// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include <libobsensor/ObSensor.hpp>

#include "utils.hpp"

#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

constexpr uint16_t kDefaultDevicePort = 8090;

std::string readInput(const char *prompt) {
#if defined(_WIN32)
    HANDLE consoleInput = GetStdHandle(STD_INPUT_HANDLE);
    DWORD  consoleMode  = 0;
    if(consoleInput != INVALID_HANDLE_VALUE && GetConsoleMode(consoleInput, &consoleMode)) {
        SetConsoleMode(consoleInput, consoleMode | ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT);
    }
#endif
    std::cout << prompt;
    std::string input;
    if(!std::getline(std::cin, input)) {
        throw std::runtime_error("Unable to read console input");
    }
    return input;
}

void printError(const ob::Error &error) {
    std::cerr << "SDK error: " << error.what() << " (type=" << error.getExceptionType() << ')' << std::endl;
}

void printMenu() {
    std::cout << R"(

SD-card image capture test
  1  Trigger image capture to SD card
  ESC/Q  Exit
)"
              << std::endl;
}

}  // namespace

int main() try {
    ob::Context                 context;
    std::shared_ptr<ob::Device> rawDevice;

    const auto connection = readInput("Connection [u]sb / [n]etwork: ");
    if(connection == "u" || connection == "U") {
        auto deviceList = context.queryDeviceList();
        if(deviceList->getCount() == 0) {
            std::cerr << "No USB Ego-series device found." << std::endl;
            return EXIT_FAILURE;
        }
        rawDevice = deviceList->getDevice(0);
        std::cout << "Using the first connected USB device." << std::endl;
    }
    else if(connection == "n" || connection == "N") {
        const auto ip = readInput("Enter device IP address: ");
        rawDevice     = context.createNetDevice(ip.c_str(), kDefaultDevicePort);
        std::cout << "Connected to network device " << ip << ':' << kDefaultDevicePort << std::endl;
    }
    else {
        std::cerr << "Unknown connection mode. Use u or n." << std::endl;
        return EXIT_FAILURE;
    }

    auto device = ob::DataAcquisitionDevice::fromDevice(rawDevice);
    if(!device->isPropertySupported(OB_PROP_SD_CARD_IMAGE_CAPTURE_BOOL, OB_PERMISSION_WRITE)) {
        std::cerr << "SD-card image capture is not supported by this device or firmware." << std::endl;
        return EXIT_FAILURE;
    }

    printMenu();
    while(true) {
        const char key = ob_smpl::waitForKeyPressed();
        if(key == ESC_KEY || key == 'q' || key == 'Q') {
            break;
        }

        if(key == '1') {
            try {
                device->triggerSDCardImageCapture();
                std::cout << "SD-card image capture trigger accepted." << std::endl;
            }
            catch(const ob::Error &error) {
                printError(error);
            }
        }
        else {
            std::cout << "Unknown key." << std::endl;
        }
    }

    return EXIT_SUCCESS;
}
catch(const ob::Error &error) {
    printError(error);
    return EXIT_FAILURE;
}
catch(const std::exception &error) {
    std::cerr << error.what() << std::endl;
    return EXIT_FAILURE;
}
