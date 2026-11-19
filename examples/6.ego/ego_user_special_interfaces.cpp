// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include <libobsensor/ObSensor.hpp>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>

namespace {

constexpr uint16_t kDeviceControlPort = 8090;

void printCommands() {
    std::cout << "Commands:\n"
                 "  get-ip\n"
                 "  set-ip <ntp-ipv4-or-ipv6>       Set the address and read it back\n"
                 "  get-interval\n"
                 "  set-interval <milliseconds>   Set the interval and verify read-back\n"
                 "  schedule-after-ms <delay-ms>   Use the host UTC clock to compute a target time\n"
                 "  schedule-at-us <utc-epoch-us>  Send the same absolute target to each device for multi-device tests\n"
                 "Schedule commands print the requested time. Check the SDK log for firmware warnings.\n";
}

void printUsage() {
    std::cout << "Run without arguments to select USB or network interactively. USB mode opens the first USB device.\n"
                 "Usage: ob_ego_user_special_interfaces (usb <index> | net <device-ipv4>) <command> [value]\n"
                 "USB mode takes a zero-based index into the SDK device list.\n";
    printCommands();
}

std::string readLine(const char *prompt) {
    std::cout << prompt << std::flush;
    std::string value;
    if(!std::getline(std::cin, value)) {
        throw std::runtime_error("Input ended before all required values were entered");
    }
    return value;
}

uint64_t parseUnsigned(const std::string &value) {
    if(value.empty() || value.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("Expected a non-negative integer");
    }
    return std::stoull(value);
}

std::shared_ptr<ob::Device> openDevice(const ob::Context &context, const std::string &transport, const char *address) {
    if(transport == "net") {
        if(!address || !*address) {
            throw std::invalid_argument("No device IP address entered");
        }
        auto device = context.createNetDevice(address, kDeviceControlPort);
        std::cout << "Connected to network device " << address << ':' << kDeviceControlPort << '\n';
        return device;
    }
    if(transport != "usb") {
        throw std::invalid_argument("Connection type must be usb or net");
    }

    const auto devices = context.queryDeviceList();
    const auto count   = devices->getCount();
    const auto index   = address ? parseUnsigned(address) : 0;
    if(address && index >= count) {
        throw std::out_of_range("Device index out of range");
    }
    const auto end = address ? static_cast<uint32_t>(index) + 1 : count;
    for(auto deviceIndex = static_cast<uint32_t>(index); deviceIndex < end; ++deviceIndex) {
        const char *type = devices->getConnectionType(deviceIndex);
        if(type && std::string(type).compare(0, 3, "USB") == 0) {
            auto device = devices->getDevice(deviceIndex);
            std::cout << "Using USB device: " << devices->getName(deviceIndex) << " (" << type << ")\n";
            return device;
        }
    }
    if(address) {
        throw std::invalid_argument("Selected device index is not a USB device");
    }
    throw std::runtime_error("No USB device found");
}

std::shared_ptr<ob::Device> openDeviceInteractively(const ob::Context &context) {
    const auto connection = readLine("Connection [u]sb / [n]etwork: ");
    if(connection == "u" || connection == "U") {
        return openDevice(context, "usb", nullptr);
    }
    if(connection == "n" || connection == "N") {
        const auto ip = readLine("Enter device IPv4 address: ");
        return openDevice(context, "net", ip.c_str());
    }
    throw std::invalid_argument("Unknown connection mode. Use u or n");
}

uint64_t exposureTimeAfterMs(uint64_t delayMs) {
    using namespace std::chrono;
    const auto nowUs = duration_cast<microseconds>(system_clock::now().time_since_epoch()).count();
    if(nowUs < 0 || delayMs == 0 || delayMs > ((std::numeric_limits<uint64_t>::max)() - static_cast<uint64_t>(nowUs)) / 1000) {
        throw std::invalid_argument("Delay must produce a future UTC timestamp that fits in uint64_t");
    }
    return static_cast<uint64_t>(nowUs) + delayMs * 1000;
}

}  // namespace

int main(int argc, char **argv) try {
    if(argc == 2 && std::string(argv[1]) == "--help") {
        printUsage();
        return EXIT_SUCCESS;
    }
    const bool interactive = argc == 1;
    if(!interactive && (argc < 4 || argc > 5)) {
        printUsage();
        return EXIT_FAILURE;
    }

    ob::Context                 context;
    std::shared_ptr<ob::Device> rawDevice;
    if(interactive) {
        rawDevice = openDeviceInteractively(context);
        printCommands();
    }

    const std::string command    = interactive ? readLine("Command: ") : argv[3];
    const bool        readsOnly  = command == "get-ip" || command == "get-interval";
    const bool        needsValue = command == "set-ip" || command == "set-interval" || command == "schedule-after-ms" || command == "schedule-at-us";
    if((!readsOnly && !needsValue) || (!interactive && argc != (needsValue ? 5 : 4))) {
        printUsage();
        return EXIT_FAILURE;
    }

    if(!interactive) {
        rawDevice = openDevice(context, argv[1], argv[2]);
    }
    const auto  device = ob::DataAcquisitionDevice::fromDevice(rawDevice);
    std::string input;
    if(needsValue) {
        input = interactive ? readLine("Value: ") : argv[4];
    }
    if(command == "get-ip" || command == "set-ip") {
        if(command == "set-ip") {
            device->setNtpServerIp(input);
        }
        std::cout << "Configured NTP server IP: " << device->getNtpServerIp() << '\n';
    }
    else if(command == "get-interval" || command == "set-interval") {
        if(command == "set-interval") {
            const auto value = parseUnsigned(input);
            if(value > static_cast<uint64_t>((std::numeric_limits<int32_t>::max)())) {
                throw std::out_of_range("NTP interval exceeds INT32_MAX milliseconds");
            }
            device->setNtpSyncIntervalMs(static_cast<int32_t>(value));
            if(device->getNtpSyncIntervalMs() != static_cast<int32_t>(value)) {
                throw std::runtime_error("NTP interval read-back does not match the requested value");
            }
            std::cout << "Verified NTP synchronization interval: " << value << " ms\n";
        }
        else {
            std::cout << "NTP synchronization interval: " << device->getNtpSyncIntervalMs() << " ms\n";
        }
    }
    else {
        if(device->isPropertySupported(OB_STRUCT_SCHEDULED_EXPOSURE_TIME, OB_PERMISSION_READ)
           || !device->isPropertySupported(OB_STRUCT_SCHEDULED_EXPOSURE_TIME, OB_PERMISSION_WRITE)) {
            throw std::runtime_error("Expected scheduled exposure to be a write-only property");
        }

        const auto value          = parseUnsigned(input);
        const auto exposureTimeUs = command == "schedule-after-ms" ? exposureTimeAfterMs(value) : value;
        device->setScheduledExposureTime(exposureTimeUs);
        std::cout << "Requested exposure time: " << exposureTimeUs << " UTC epoch us\n";
    }

    return EXIT_SUCCESS;
}
catch(const ob::Error &error) {
    std::cerr << "SDK error: " << error.what() << '\n';
    return EXIT_FAILURE;
}
catch(const std::exception &error) {
    std::cerr << error.what() << '\n';
    return EXIT_FAILURE;
}
