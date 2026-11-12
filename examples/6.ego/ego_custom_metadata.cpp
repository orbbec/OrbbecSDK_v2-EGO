// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

// Write an external JSON file through setCustomMetadataFromJsonFile.
// OB_STRUCT_CUSTOM_METADATA_JSON is write-only; device readback is unsupported.

#include <libobsensor/ObSensor.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {

constexpr std::uint16_t kDefaultDevicePort = 8090;

std::string readInput(const char *prompt) {
    std::cout << prompt;
    std::string input;
    if(!std::getline(std::cin, input)) {
        throw std::runtime_error("Unable to read console input");
    }
    return input;
}

std::string trim(const std::string &input) {
    const auto first = input.find_first_not_of(" \t\r\n");
    if(first == std::string::npos) {
        return "";
    }
    return input.substr(first, input.find_last_not_of(" \t\r\n") - first + 1);
}

std::string readJsonPath() {
    auto path = trim(readInput("Drag one JSON file into this terminal, then press Enter: "));
    // Accept quoted paths with spaces, including PowerShell's & 'path' form.
    if(!path.empty() && path.front() == '&') {
        path = trim(path.substr(1));
    }
    if(path.size() >= 2 && ((path.front() == '"' && path.back() == '"') || (path.front() == '\'' && path.back() == '\''))) {
        const char quote = path.front();
        path = path.substr(1, path.size() - 2);
        if(quote == '\'') {
            // PowerShell escapes an apostrophe inside a single-quoted path by doubling it.
            std::size_t position = 0;
            while((position = path.find("''", position)) != std::string::npos) {
                path.erase(position, 1);
                ++position;
            }
        }
    }
    if(path.empty()) {
        throw std::runtime_error("JSON file path is empty");
    }
    return path;
}

void printError(const ob::Error &error) {
    std::cerr << "FAIL: SDK error: " << error.what() << " (type=" << error.getExceptionType() << ')' << std::endl;
}

void printMenu() {
    std::cout << R"(

Ego custom metadata JSON test
  1  Write a local JSON file to the device
  Q  Exit
Enter a selection and press Enter. Drag the JSON file at the path prompt.
The JSON root must be an object; compact UTF-8 JSON must not exceed 1000 bytes.
Writing replaces the device's current custom metadata.
Device metadata readback is unsupported (property 1100 is write-only).
)" << std::endl;
}

}  // namespace

int main() try {
    ob::Context                 context;
    std::shared_ptr<ob::Device> rawDevice;

    const auto connection = trim(readInput("Connection [u]sb / [n]etwork: "));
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
        const auto ip = trim(readInput("Enter device IP address: "));
        rawDevice = context.createNetDevice(ip.c_str(), kDefaultDevicePort);
        std::cout << "Connected to network device " << ip << ':' << kDefaultDevicePort << std::endl;
    }
    else {
        throw std::runtime_error("Unknown connection mode. Use u or n.");
    }

    auto device = ob::DataAcquisitionDevice::fromDevice(rawDevice);
    if(!device->isPropertySupported(OB_STRUCT_CUSTOM_METADATA_JSON, OB_PERMISSION_WRITE)) {
        throw std::runtime_error("Custom metadata JSON (property 1100) is not supported for writing by this device or firmware.");
    }

    bool failed = false;
    while(true) {
        printMenu();
        const auto selection = trim(readInput("Selection: "));
        if(selection == "q" || selection == "Q") {
            break;
        }
        if(selection != "1") {
            std::cout << "Unknown selection." << std::endl;
            continue;
        }

        try {
            const auto path = readJsonPath();
            std::cout << "Writing metadata from: " << path << std::endl;
            // Let the SDK validate and compact the original external file.
            device->setCustomMetadataFromJsonFile(path);
            std::cout << "PASS: setCustomMetadataFromJsonFile succeeded." << std::endl;
        }
        catch(const ob::Error &error) {
            failed = true;
            printError(error);
        }
        catch(const std::exception &error) {
            failed = true;
            std::cerr << "FAIL: " << error.what() << std::endl;
        }
    }
    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
catch(const ob::Error &error) {
    printError(error);
    return EXIT_FAILURE;
}
catch(const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << std::endl;
    return EXIT_FAILURE;
}
