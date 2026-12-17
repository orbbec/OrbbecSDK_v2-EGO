#include "libobsensor/h/OmniBle.h"
#include "libobsensor/h/Property.h"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr int      kConnectTimeoutMs           = 5000;
constexpr uint32_t kRecordingDirectoryProperty = OB_STRUCT_FW_RECORDING_DIRECTORY;
constexpr uint32_t kRecordingFileNameProperty  = OB_STRUCT_FW_RECORDING_FILE_NAME;
constexpr char     kDefaultDirectory[]         = "/sdcard/3DCamera/Record";
constexpr char     kDefaultFileName[]          = "omnible_sample.obr";

std::string LastError(OmniBleHandle handle) {
    size_t required = 0;
    if(omnible_get_last_error(handle, nullptr, 0, &required) != OMNIBLE_STATUS_OK || required == 0) {
        return {};
    }
    std::string message(required, '\0');
    if(omnible_get_last_error(handle, &message[0], message.size(), &required) != OMNIBLE_STATUS_OK) {
        return "failed to retrieve last error";
    }
    if(!message.empty() && message.back() == '\0')
        message.pop_back();
    return message;
}

void PrintStatus(OmniBleHandle handle, const char *operation, OmniBleStatus status) {
    std::cout << operation << ": " << (status == OMNIBLE_STATUS_OK ? "OK" : "FAILED") << " (status=" << static_cast<int>(status) << ")";
    if(status != OMNIBLE_STATUS_OK) {
        const std::string error = LastError(handle);
        if(!error.empty())
            std::cout << ", error=" << error;
    }
    std::cout << '\n';
}

void QueryRecordingText(OmniBleHandle handle, const char *command, uint32_t property_id) {
    uint8_t            *data      = nullptr;
    size_t              data_size = 0;
    const OmniBleStatus status    = omnible_get_structured_data(handle, property_id, &data, &data_size, nullptr);
    PrintStatus(handle, command, status);
    if(status == OMNIBLE_STATUS_OK) {
        if(data_size == 0) {
            std::cout << "  value: <empty/default>\n";
        }
        else if(data_size < 2) {
            std::cout << "  Invalid response: missing text length.\n";
        }
        else {
            const size_t text_size = static_cast<size_t>(data[0]) | (static_cast<size_t>(data[1]) << 8);
            if(text_size > data_size - 2) {
                std::cout << "  Invalid response: text length exceeds payload.\n";
            }
            else {
                std::cout << "  value: " << std::string(reinterpret_cast<const char *>(data + 2), text_size) << '\n';
            }
        }
    }
    omnible_free_memory(data);
}

void PrintHelp(bool connected) {
    std::cout << "\nCommands:\n"
              << "  scan                                      Scan BLE devices\n"
              << "  connect <index>                           Connect a listed device\n"
              << "  quit                                      Exit sample\n";
    if(connected) {
        std::cout << "  omnible_set_recording_directory [path]   Set recording directory\n"
                  << "  omnible_set_recording_file_name [name]   Set recording file name\n"
                  << "  omnible_set_recording_file_name_empty    Restore default recording file name\n"
                  << "  omnible_get_recording_directory           Read recording directory\n"
                  << "  omnible_get_recording_file_name           Read recording file name\n"
                  << "  omnible_start_recording                  Start recording\n"
                  << "  omnible_stop_recording                   Stop recording\n"
                  << "  disconnect                                Disconnect device\n";
    }
}

bool ScanDevices(OmniBleHandle handle, std::vector<OmniBleDeviceInfo> *devices) {
    if(devices == nullptr)
        return false;
    devices->clear();
    size_t        count  = 0;
    OmniBleStatus status = omnible_scan_devices(handle, 5000, nullptr, &count);
    if(status != OMNIBLE_STATUS_OK) {
        PrintStatus(handle, "scan", status);
        return false;
    }
    if(count == 0)
        return true;

    devices->resize(count);
    for(;;) {
        size_t capacity = devices->size();
        status          = omnible_scan_devices(handle, 5000, devices->data(), &capacity);
        if(status == OMNIBLE_STATUS_OK) {
            devices->resize(capacity);
            return true;
        }
        if(status != OMNIBLE_STATUS_BUFFER_TOO_SMALL) {
            PrintStatus(handle, "scan", status);
            devices->clear();
            return false;
        }
        devices->resize(capacity);
    }
}

void PrintDevices(const std::vector<OmniBleDeviceInfo> &devices) {
    std::cout << "\nDiscovered devices:\n";
    for(size_t index = 0; index < devices.size(); ++index) {
        const char *name    = devices[index].device_name[0] != '\0' ? devices[index].device_name : "<unnamed>";
        const char *address = devices[index].device_address[0] != '\0' ? devices[index].device_address : "<no-address>";
        std::cout << "  [" << (index + 1) << "] " << name << " [" << address << "] RSSI=" << devices[index].rssi
                  << " connectable=" << (devices[index].is_connectable ? "yes" : "no") << '\n';
    }
    if(devices.empty())
        std::cout << "  No devices found.\n";
}

}  // namespace

int main() {
    std::string   directory = kDefaultDirectory;
    std::string   file_name = kDefaultFileName;
    OmniBleHandle handle    = nullptr;
    OmniBleStatus status    = omnible_create(&handle);
    if(status != OMNIBLE_STATUS_OK || handle == nullptr) {
        std::cerr << "omnible_create failed, status=" << static_cast<int>(status) << '\n';
        return 1;
    }

    std::vector<OmniBleDeviceInfo> devices;
    bool                           connected = false;
    bool                           recording = false;
    std::cout << "Scanning BLE devices...\n";
    ScanDevices(handle, &devices);
    for(;;) {
        PrintDevices(devices);
        std::cout << "\nDirectory: " << directory << "\nFile name: " << file_name << '\n';
        PrintHelp(connected);
        std::cout << (connected ? "omnible> " : "scan> ") << std::flush;

        std::string line;
        if(!std::getline(std::cin, line))
            break;
        std::istringstream input(line);
        std::string        command;
        input >> command;
        if(command.empty())
            continue;

        if(command == "quit" || command == "exit") {
            break;
        }
        else if(command == "help") {
            continue;
        }
        else if(command == "scan") {
            if(connected) {
                std::cout << "Disconnect before scanning.\n";
                continue;
            }
            std::cout << "Scanning BLE devices...\n";
            ScanDevices(handle, &devices);
        }
        else if(command == "connect") {
            size_t number = 0;
            if(!(input >> number) || number == 0 || number > devices.size() || devices[number - 1].is_connectable == 0) {
                std::cout << "Usage: connect <valid connectable device index>.\n";
                continue;
            }
            const OmniBleDeviceInfo &device = devices[number - 1];
            status                          = device.device_address[0] != '\0' ? omnible_connect_by_address(handle, device.device_address, kConnectTimeoutMs)
                                                                               : omnible_connect_by_name(handle, device.device_name, kConnectTimeoutMs);
            PrintStatus(handle, "connect", status);
            connected = status == OMNIBLE_STATUS_OK;
        }
        else if(command == "disconnect") {
            if(!connected) {
                std::cout << "No device is connected.\n";
                continue;
            }
            if(recording) {
                status = omnible_stop_recording(handle);
                PrintStatus(handle, "omnible_stop_recording", status);
                recording = false;
            }
            omnible_disconnect(handle);
            connected = false;
        }
        else if(command == "omnible_set_recording_directory") {
            if(!connected) {
                std::cout << "Connect a device first.\n";
                continue;
            }
            std::string value;
            std::getline(input >> std::ws, value);
            if(value.empty())
                value = directory;
            status = omnible_set_recording_directory(handle, value.c_str());
            PrintStatus(handle, command.c_str(), status);
            if(status == OMNIBLE_STATUS_OK)
                directory = value;
        }
        else if(command == "omnible_set_recording_file_name") {
            if(!connected) {
                std::cout << "Connect a device first.\n";
                continue;
            }
            std::string value;
            std::getline(input >> std::ws, value);
            if(value.empty())
                value = file_name;
            status = omnible_set_recording_file_name(handle, value.c_str());
            PrintStatus(handle, command.c_str(), status);
            if(status == OMNIBLE_STATUS_OK)
                file_name = value;
        }
        else if(command == "omnible_set_recording_file_name_empty") {
            if(!connected) {
                std::cout << "Connect a device first.\n";
                continue;
            }
            status = omnible_set_recording_file_name(handle, "");
            PrintStatus(handle, command.c_str(), status);
            if(status == OMNIBLE_STATUS_OK)
                file_name.clear();
        }
        else if(command == "omnible_get_recording_directory") {
            if(!connected) {
                std::cout << "Connect a device first.\n";
                continue;
            }
            QueryRecordingText(handle, command.c_str(), kRecordingDirectoryProperty);
        }
        else if(command == "omnible_get_recording_file_name") {
            if(!connected) {
                std::cout << "Connect a device first.\n";
                continue;
            }
            QueryRecordingText(handle, command.c_str(), kRecordingFileNameProperty);
        }
        else if(command == "omnible_start_recording") {
            if(!connected) {
                std::cout << "Connect a device first.\n";
                continue;
            }
            status = omnible_start_recording(handle);
            PrintStatus(handle, command.c_str(), status);
            if(status == OMNIBLE_STATUS_OK)
                recording = true;
        }
        else if(command == "omnible_stop_recording") {
            if(!connected) {
                std::cout << "Connect a device first.\n";
                continue;
            }
            status = omnible_stop_recording(handle);
            PrintStatus(handle, command.c_str(), status);
            if(status == OMNIBLE_STATUS_OK)
                recording = false;
        }
        else {
            std::cout << "Unknown command. Type help to list commands.\n";
        }
    }

    if(recording) {
        status = omnible_stop_recording(handle);
        PrintStatus(handle, "stop_recording", status);
    }
    if(connected)
        omnible_disconnect(handle);
    omnible_destroy(handle);
    return 0;
}
