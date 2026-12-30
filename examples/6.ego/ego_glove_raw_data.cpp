// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include <libobsensor/ObSensor.hpp>

#include "utils.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

constexpr uint16_t kDefaultDevicePort = 8090;
constexpr uint32_t kRawHeaderSize     = 15;  // Header(3) + Seq(2) + Timestamp(8) + PayloadLength(2)
constexpr uint32_t kRawCrcSize        = 4;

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

uint16_t readLittleEndianUint16(const uint8_t *data) {
    return static_cast<uint16_t>(data[0]) | static_cast<uint16_t>(data[1] << 8);
}

uint64_t readLittleEndianUint64(const uint8_t *data) {
    uint64_t value = 0;
    for(uint32_t i = 0; i < 8; ++i) {
        value |= static_cast<uint64_t>(data[i]) << (i * 8);
    }
    return value;
}

std::string bytesToHex(const uint8_t *data, uint32_t size) {
    std::ostringstream output;
    output << std::uppercase << std::hex << std::setfill('0');
    for(uint32_t i = 0; i < size; ++i) {
        if(i != 0) {
            output << ' ';
        }
        output << std::setw(2) << static_cast<unsigned int>(data[i]);
    }
    return output.str();
}

void inspectRawProtocolPacket(const std::shared_ptr<ob::Frame> &frame) {
    const auto packetSize = frame->getDataSize();
    const auto data       = frame->getData();
    const auto minimumSize = kRawHeaderSize + kRawCrcSize;

    if(data == nullptr || packetSize < minimumSize) {
        std::cout << "  protocol: INVALID, packet is shorter than " << minimumSize << " bytes" << std::endl;
        return;
    }

    const bool headerValid = data[0] == 'G' && data[1] == 'L' && data[2] == 'O';
    const auto sequence    = readLittleEndianUint16(data + 3);
    const auto timestamp   = readLittleEndianUint64(data + 5);
    const auto payloadSize = readLittleEndianUint16(data + 13);
    const auto expectedSize = kRawHeaderSize + payloadSize + kRawCrcSize;
    const bool lengthValid  = expectedSize == packetSize;
    // Use only bytes that are actually present. A malformed PayloadLength
    // must never make the diagnostic sample read past the frame.
    const auto actualPayloadSize = packetSize - minimumSize;
    const auto payloadBytes = (std::min)((std::min)(static_cast<uint32_t>(payloadSize), actualPayloadSize), 8U);
    const auto crcOffset = lengthValid ? kRawHeaderSize + payloadSize : packetSize - kRawCrcSize;

    std::cout << "  protocol: header=" << bytesToHex(data, 3) << (headerValid ? " [OK]" : " [INVALID]")
              << ", seq=" << sequence << ", timestamp=" << timestamp << ", payloadLength=" << payloadSize
              << ", length=" << packetSize << (lengthValid ? " [OK]" : " [INVALID]") << std::endl;
    std::cout << "  payload[0.." << payloadBytes << "]=" << bytesToHex(data + kRawHeaderSize, payloadBytes)
              << ", crc=" << bytesToHex(data + crcOffset, kRawCrcSize)
              << (lengthValid ? " [offset=PayloadLength]" : " [offset=packet tail]") << std::endl;
}

}  // namespace

int main() try {
    ob::Context context;
    const auto  ip = readInput("Enter WristHub-1 device IP address: ");
    if(ip.empty()) {
        std::cerr << "Device IP address must not be empty." << std::endl;
        return EXIT_FAILURE;
    }

    auto device = context.createNetDevice(ip.c_str(), kDefaultDevicePort);
    std::cout << "Connected to network device " << ip << ':' << kDefaultDevicePort << std::endl;

    auto rawSensor = device->getSensor(OB_SENSOR_RAW_DATA);
    if(!rawSensor) {
        std::cerr << "RAW DATA sensor is not available." << std::endl;
        return EXIT_FAILURE;
    }

    auto profileList = rawSensor->getStreamProfileList();
    if(!profileList || profileList->getCount() == 0) {
        std::cerr << "RAW DATA stream profile is not available." << std::endl;
        return EXIT_FAILURE;
    }

    std::shared_ptr<ob::StreamProfile> rawProfile;
    for(uint32_t i = 0; i < profileList->getCount(); ++i) {
        auto profile = profileList->getProfile(i);
        if(profile && profile->getType() == OB_STREAM_RAW_DATA) {
            rawProfile = profile;
            break;
        }
    }

    if(!rawProfile) {
        std::cerr << "No OB_STREAM_RAW_DATA profile is available." << std::endl;
        return EXIT_FAILURE;
    }

    rawSensor->start(rawProfile, [](std::shared_ptr<ob::Frame> frame) {
        if(!frame) {
            return;
        }

        // One SDK callback corresponds to one received RAW DATA packet.
        // The payload is intentionally not parsed, joined, filtered, or modified.
        std::cout << "RAW DATA packet: index=" << frame->getIndex() << ", size=" << frame->getDataSize()
                  << " bytes, timestamp=" << frame->getTimeStampUs() << " us" << std::endl;
        inspectRawProtocolPacket(frame);
    });

    std::cout << "RAW DATA stream started. Press q or ESC to stop." << std::endl;
    while(true) {
        const char key = ob_smpl::waitForKeyPressed();
        if(key == 27 || key == 'q' || key == 'Q') {
            break;
        }
    }

    rawSensor->stop();
    return EXIT_SUCCESS;
}
catch(const ob::Error &error) {
    std::cerr << "SDK error: " << error.what() << " (type=" << error.getExceptionType() << ')' << std::endl;
    return EXIT_FAILURE;
}
catch(const std::exception &error) {
    std::cerr << "Error: " << error.what() << std::endl;
    return EXIT_FAILURE;
}
