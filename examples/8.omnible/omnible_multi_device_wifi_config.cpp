#include "libobsensor/h/OmniBle.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>
#endif

namespace {

// Append one record per line. FILE_APPEND_DATA keeps concurrent writers from
// splitting a record; on POSIX a process-wide mutex guards the stream. The demo
// carries its own copy because the release package ships no src/ tree.
bool AppendLogLine(const std::string& path, const std::string& line) {
    const std::string record = line + '\n';
#if defined(_WIN32)
    HANDLE file = CreateFileA(path.c_str(), FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const bool ok = record.size() <= MAXDWORD &&
                    WriteFile(file, record.data(), static_cast<DWORD>(record.size()), &written, nullptr) &&
                    written == record.size();
    CloseHandle(file);
    return ok;
#else
    static std::mutex file_mutex;
    std::lock_guard<std::mutex> guard(file_mutex);
    std::ofstream file(path, std::ios::app | std::ios::binary);
    file.write(record.data(), static_cast<std::streamsize>(record.size()));
    file.flush();
    return file.good();
#endif
}

std::mutex g_print_mutex;
std::string g_log_path;
std::string g_session_tag;
std::string g_executable_name = "MultiDeviceWifiConfigDemo";
std::atomic<uint32_t> g_iteration{0};
constexpr uint32_t kScanTimeoutMs = 3000;

std::string ExecutableNameFromPath(const char* path) {
    if (path == nullptr || path[0] == '\0') {
        return g_executable_name;
    }

    const std::string full_path(path);
    const size_t separator = full_path.find_last_of("\\/");
    return separator == std::string::npos ? full_path : full_path.substr(separator + 1);
}

std::string MakeTimestamp(const char* format) {
    const auto now = std::chrono::system_clock::now();
    const std::time_t now_time = std::chrono::system_clock::to_time_t(now);
    std::tm local_tm{};
#if defined(_WIN32)
    localtime_s(&local_tm, &now_time);
#else
    localtime_r(&now_time, &local_tm);
#endif

    char buffer[64] = {};
    if (std::strftime(buffer, sizeof(buffer), format, &local_tm) == 0) {
        return "time-format-error";
    }
    return std::string(buffer);
}

std::string MakeLogTimestamp() {
    const auto now = std::chrono::system_clock::now();
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

    std::ostringstream stream;
    stream << MakeTimestamp("%Y-%m-%d %H:%M:%S") << '.' << std::setw(3) << std::setfill('0') << millis.count();
    return stream.str();
}

std::string MakeSessionTag() {
    std::ostringstream stream;
    stream << MakeTimestamp("%Y%m%d_%H%M%S");
#if defined(_WIN32)
    stream << "_pid" << _getpid();
#endif
    return stream.str();
}

bool InitializeLogFile(const std::string& requested_path) {
    std::lock_guard<std::mutex> lock(g_print_mutex);
    g_log_path = requested_path.empty() ? "MultiDeviceWifiConfigDemo.log" : requested_path;
    g_session_tag = MakeSessionTag();
    return AppendLogLine(
        g_log_path, "===== Session " + g_session_tag + " started at " + MakeTimestamp("%Y-%m-%d %H:%M:%S") + " =====");
}

void WriteLog(const char* level, const std::string& message, bool write_to_stderr = false) {
    std::ostringstream stream;
    stream << '[' << MakeLogTimestamp() << "][" << level << "] " << message;
    const std::string line = stream.str();

    std::lock_guard<std::mutex> lock(g_print_mutex);
    if (write_to_stderr) {
        std::cerr << line << '\n';
        std::cerr.flush();
    } else {
        std::cout << line << '\n';
        std::cout.flush();
    }

    AppendLogLine(g_log_path, line);
}

void LogInfo(const std::string& message) { WriteLog("INFO", message); }

void LogWarning(const std::string& message) { WriteLog("WARN", message); }

void LogError(const std::string& message) { WriteLog("ERROR", message, true); }

bool ExtractLogFileArgument(int argc, char** argv, std::vector<char*>* remaining_arguments,
                            std::string* log_file_path, std::string* error) {
    if (remaining_arguments == nullptr || log_file_path == nullptr || error == nullptr) {
        return false;
    }

    remaining_arguments->clear();
    if (argc > 0) {
        remaining_arguments->push_back(argv[0]);
    }

    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) != "--log-file") {
            remaining_arguments->push_back(argv[i]);
            continue;
        }

        if (++i >= argc || argv[i][0] == '\0') {
            *error = "--log-file requires a non-empty file path.";
            return false;
        }
        if (!log_file_path->empty()) {
            *error = "--log-file may only be specified once.";
            return false;
        }
        *log_file_path = argv[i];
    }
    return true;
}

bool ConfigureLibraryLogOutput() {
#if defined(_WIN32)
    return _putenv_s("OMNIBLE_LOG_FILE", g_log_path.c_str()) == 0 &&
           _putenv_s("OMNIBLE_TRACE", "1") == 0;
#else
    return setenv("OMNIBLE_LOG_FILE", g_log_path.c_str(), 1) == 0 && setenv("OMNIBLE_TRACE", "1", 1) == 0;
#endif
}

bool TryParseUint32(const char* text, uint32_t* value) {
    if (text == nullptr || text[0] == '\0' || value == nullptr) {
        return false;
    }

    errno = 0;
    char* end = nullptr;
    const unsigned long parsed = std::strtoul(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0' ||
        parsed > std::numeric_limits<uint32_t>::max()) {
        return false;
    }

    *value = static_cast<uint32_t>(parsed);
    return true;
}

bool IsKnownStressOption(const std::string& argument) {
    return argument == "--device" || argument == "--iterations" || argument == "--iteration-interval-ms";
}

bool ParseStressArguments(int argc, char** argv, std::vector<std::string>* device_names, uint32_t* iterations,
                          uint32_t* iteration_interval_ms,
                          std::string* error) {
    if (device_names == nullptr || iterations == nullptr || iteration_interval_ms == nullptr || error == nullptr) {
        return false;
    }

    *iterations = 1;
    *iteration_interval_ms = 3000;

    bool uses_named_options = false;
    for (int i = 3; i < argc; ++i) {
        if (IsKnownStressOption(argv[i]) || std::string(argv[i]).rfind("--", 0) == 0) {
            uses_named_options = true;
            break;
        }
    }

    if (uses_named_options) {
        for (int i = 3; i < argc; ++i) {
            const std::string argument = argv[i];
            if (argument == "--device") {
                if (++i >= argc) {
                    *error = "--device requires a device name.";
                    return false;
                }
                device_names->emplace_back(argv[i]);
                continue;
            }

            if (argument == "--iterations" || argument == "--iteration-interval-ms") {
                if (++i >= argc) {
                    *error = argument + " requires an unsigned integer value.";
                    return false;
                }

                uint32_t value = 0;
                if (!TryParseUint32(argv[i], &value)) {
                    *error = argument + " must be an unsigned integer.";
                    return false;
                }
                if (argument == "--iterations") {
                    *iterations = value;
                } else {
                    *iteration_interval_ms = value;
                }
                continue;
            }

            if (argument.rfind("--", 0) == 0) {
                *error = "Unknown stress-test option: " + argument;
                return false;
            }
            device_names->push_back(argument);
        }
    } else {
        int first_numeric_argument = argc;
        uint32_t positional_values[2]{};
        size_t positional_value_count = 0;
        while (first_numeric_argument > 3 && positional_value_count < 2) {
            uint32_t value = 0;
            if (!TryParseUint32(argv[first_numeric_argument - 1], &value)) {
                break;
            }
            positional_values[1 - positional_value_count++] = value;
            --first_numeric_argument;
        }

        device_names->assign(argv + 3, argv + first_numeric_argument);
        const size_t value_start = 2 - positional_value_count;
        if (positional_value_count > 0) {
            *iterations = positional_values[value_start];
        }
        if (positional_value_count > 1) {
            *iteration_interval_ms = positional_values[value_start + 1];
        }
    }

    if (device_names->empty()) {
        *error = "Stress testing requires at least one device name.";
        return false;
    }
    if (*iterations == 0) {
        *error = "Iterations must be a positive integer.";
        return false;
    }
    return true;
}

void Print(const std::string& text) {
    LogInfo(text);
}

const char* BatchStateText(OmniBleBatchProvisionState state) {
    switch (state) {
        case OMNIBLE_BATCH_PROVISION_QUEUED:
            return "QUEUED";
        case OMNIBLE_BATCH_PROVISION_CONNECTING:
            return "CONNECTING";
        case OMNIBLE_BATCH_PROVISION_PROVISIONING:
            return "PROVISIONING";
        case OMNIBLE_BATCH_PROVISION_REQUESTING_IP:
            return "REQUESTING_IP";
        case OMNIBLE_BATCH_PROVISION_SUCCEEDED:
            return "SUCCESS";
        case OMNIBLE_BATCH_PROVISION_FAILED:
            return "FAILED";
        default:
            return "UNKNOWN";
    }
}

struct DeviceAttemptRecord {
    std::string device_name;
    std::string device_address;
    bool succeeded = false;
    int status = 0;
    uint64_t total_elapsed_ms = 0;
    std::string ip_address;
    std::string reason;
};

struct IterationRecord {
    uint32_t iteration = 0;
    int batch_status = 0;
    uint64_t batch_elapsed_ms = 0;
    size_t device_count = 0;
    std::vector<DeviceAttemptRecord> attempts;
};

struct StressCollector {
    std::mutex mutex;
    uint32_t current_iteration = 0;
    std::vector<IterationRecord> iterations;
};

size_t SucceededAttemptCount(const IterationRecord& record) {
    return static_cast<size_t>(std::count_if(
        record.attempts.begin(), record.attempts.end(),
        [](const DeviceAttemptRecord& attempt) { return attempt.succeeded; }));
}

bool IterationSucceeded(const IterationRecord& record) {
    return record.batch_status == OMNIBLE_STATUS_OK && SucceededAttemptCount(record) == record.device_count;
}

void PrintBatchProgress(const OmniBleBatchProvisionResult* result, void* user_data) {
    if (result == nullptr) {
        return;
    }

    const char* device_name = result->device.device_name[0] != '\0' ? result->device.device_name : "<unnamed>";
    const char* device_address =
        result->device.device_address[0] != '\0' ? result->device.device_address : "<no-address>";
    std::ostringstream message;
    message << "iteration=" << g_iteration.load() << " " << BatchStateText(result->state)
            << ": [" << result->device_index << "] \"" << device_name
            << "\" [" << device_address << "]";
    if (result->device.rssi != 0) {
        message << " rssi=" << static_cast<int>(result->device.rssi) << " dBm";
    }

    if (result->state == OMNIBLE_BATCH_PROVISION_QUEUED) {
        Print(message.str());
        return;
    }

    message << " queue=" << result->queue_elapsed_ms << " ms";
    if (result->state == OMNIBLE_BATCH_PROVISION_PROVISIONING ||
        result->state == OMNIBLE_BATCH_PROVISION_REQUESTING_IP ||
        result->state == OMNIBLE_BATCH_PROVISION_SUCCEEDED ||
        result->state == OMNIBLE_BATCH_PROVISION_FAILED) {
        message << " connect=" << result->connect_elapsed_ms << " ms";
    }
    if (result->state == OMNIBLE_BATCH_PROVISION_REQUESTING_IP ||
        result->state == OMNIBLE_BATCH_PROVISION_SUCCEEDED ||
        result->state == OMNIBLE_BATCH_PROVISION_FAILED) {
        message << " configure=" << result->configure_elapsed_ms << " ms";
    }
    if (result->state == OMNIBLE_BATCH_PROVISION_SUCCEEDED ||
        result->state == OMNIBLE_BATCH_PROVISION_FAILED) {
        message << " ip=" << result->ip_elapsed_ms << " ms"
                << " total=" << result->total_elapsed_ms << " ms"
                << " status=" << static_cast<int>(result->status);
        if (result->ip[0] != '\0') {
            message << " ip_address=" << result->ip;
        }
        if (result->reason[0] != '\0') {
            message << " - " << result->reason;
        }

        auto* collector = static_cast<StressCollector*>(user_data);
        if (collector != nullptr) {
            DeviceAttemptRecord record;
            record.device_name = device_name;
            record.device_address = device_address;
            record.succeeded = result->state == OMNIBLE_BATCH_PROVISION_SUCCEEDED;
            record.status = static_cast<int>(result->status);
            record.total_elapsed_ms = result->total_elapsed_ms;
            record.ip_address = result->ip;
            record.reason = result->reason;

            std::lock_guard<std::mutex> lock(collector->mutex);
            if (collector->iterations.empty() ||
                collector->iterations.back().iteration != collector->current_iteration) {
                IterationRecord iteration_record;
                iteration_record.iteration = collector->current_iteration;
                collector->iterations.push_back(std::move(iteration_record));
            }
            collector->iterations.back().attempts.push_back(std::move(record));
        }
    }
    Print(message.str());
}

struct SelectedDeviceIdentity {
    std::string name;
    std::string address;
};

bool MatchSelectedDevice(const std::vector<OmniBleDeviceInfo>& devices,
                         const SelectedDeviceIdentity& identity, size_t* matched_index) {
    if (!identity.name.empty()) {
        const auto by_name = std::find_if(devices.begin(), devices.end(), [&](const OmniBleDeviceInfo& device) {
            return device.is_connectable != 0 && identity.name == device.device_name;
        });
        if (by_name != devices.end()) {
            *matched_index = static_cast<size_t>(std::distance(devices.begin(), by_name));
            return true;
        }
    }
    if (!identity.address.empty()) {
        const auto by_address = std::find_if(devices.begin(), devices.end(), [&](const OmniBleDeviceInfo& device) {
            return device.is_connectable != 0 && identity.address == device.device_address;
        });
        if (by_address != devices.end()) {
            *matched_index = static_cast<size_t>(std::distance(devices.begin(), by_address));
            return true;
        }
    }
    return false;
}

bool ReadSnapshotDevices(OmniBleScanSnapshot snapshot, std::vector<OmniBleDeviceInfo>* devices) {
    if (snapshot == nullptr || devices == nullptr) return false;
    size_t count = 0;
    if (omnible_get_scan_snapshot_devices(snapshot, nullptr, &count) != OMNIBLE_STATUS_OK || count == 0) {
        return false;
    }
    devices->resize(count);
    return omnible_get_scan_snapshot_devices(snapshot, devices->data(), &count) == OMNIBLE_STATUS_OK;
}

bool RescanSelectedDevices(uint32_t scan_timeout_ms, const std::vector<SelectedDeviceIdentity>& identities,
                           OmniBleScanSnapshot* snapshot, std::vector<size_t>* selected) {
    if (snapshot == nullptr || selected == nullptr || identities.size() != selected->size()) {
        return false;
    }

    // A stale snapshot entry is not sufficient for a stress-test iteration:
    // continuing would spend up to three connection timeouts on a device that
    // was not seen by the latest scan. Recreate the snapshot from a successful
    // scan so the selected indices and native peripheral objects describe the
    // same observation. The initial scan is followed by at most three retries,
    // each after a three-second settling period.
    constexpr uint32_t kMaxScanRetries = 3;
    for (uint32_t retry = 0; retry <= kMaxScanRetries; ++retry) {
        if (retry != 0) {
            LogInfo("Waiting 3000 ms before scan retry " + std::to_string(retry) + "/" +
                    std::to_string(kMaxScanRetries) + ".");
            std::this_thread::sleep_for(std::chrono::seconds(3));
        }
        LogInfo("Scanning selected devices (attempt " + std::to_string(retry + 1) + "/" +
                std::to_string(kMaxScanRetries + 1) + ")...");

        OmniBleScanSnapshot fresh_snapshot = nullptr;
        const auto scan_status = omnible_create_scan_snapshot(static_cast<int>(scan_timeout_ms), &fresh_snapshot);
        if (scan_status != OMNIBLE_STATUS_OK || fresh_snapshot == nullptr) {
            LogWarning("Scan attempt " + std::to_string(retry + 1) + " failed with status " +
                       std::to_string(scan_status) + ".");
            if (fresh_snapshot != nullptr) omnible_destroy_scan_snapshot(fresh_snapshot);
            continue;
        }

        size_t device_count = 0;
        OmniBleStatus status = omnible_get_scan_snapshot_devices(fresh_snapshot, nullptr, &device_count);
        std::vector<OmniBleDeviceInfo> devices;
        if (status == OMNIBLE_STATUS_OK && device_count != 0) {
            devices.resize(device_count);
            status = omnible_get_scan_snapshot_devices(fresh_snapshot, devices.data(), &device_count);
        }
        if (status != OMNIBLE_STATUS_OK) {
            LogWarning("Could not read scan attempt " + std::to_string(retry + 1) +
                       " results with status " + std::to_string(status) + ".");
            omnible_destroy_scan_snapshot(fresh_snapshot);
            continue;
        }

        std::vector<size_t> refreshed_selected;
        std::vector<size_t> missing_positions;
        refreshed_selected.reserve(identities.size());
        for (size_t position = 0; position < identities.size(); ++position) {
            size_t matched_index = 0;
            if (MatchSelectedDevice(devices, identities[position], &matched_index)) {
                refreshed_selected.push_back(matched_index);
            } else {
                missing_positions.push_back(position);
            }
        }

        if (missing_positions.empty()) {
            omnible_destroy_scan_snapshot(*snapshot);
            *snapshot = fresh_snapshot;
            *selected = std::move(refreshed_selected);
            LogInfo("Scan attempt " + std::to_string(retry + 1) + " found all " +
                    std::to_string(identities.size()) + " selected devices; snapshot replaced.");
            return true;
        }

        std::ostringstream missing_message;
        missing_message << "Scan attempt " << (retry + 1) << " did not find "
                        << missing_positions.size() << " selected device(s):";
        for (size_t position : missing_positions) {
            missing_message << " [" << position << "] \"" << identities[position].name << "\""
                            << " [" << identities[position].address << "]";
        }
        LogWarning(missing_message.str());
        omnible_destroy_scan_snapshot(fresh_snapshot);
    }

    std::ostringstream final_message;
    final_message << "Selected devices are still missing after " << kMaxScanRetries
                  << " scan retries; aborting the stress test before provisioning:";
    for (const auto& identity : identities) {
        final_message << " [\"" << identity.name << "\" " << identity.address << "]";
    }
    LogError(final_message.str());
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    g_executable_name = ExecutableNameFromPath(argc > 0 ? argv[0] : nullptr);
    std::vector<char*> remaining_arguments;
    std::string requested_log_path;
    std::string argument_error;
    if (!ExtractLogFileArgument(argc, argv, &remaining_arguments, &requested_log_path, &argument_error)) {
        std::cerr << "Invalid logging argument: " << argument_error << '\n';
        return 1;
    }
    argc = static_cast<int>(remaining_arguments.size());
    argv = remaining_arguments.data();

    if (!InitializeLogFile(requested_log_path)) {
        std::cerr << "Failed to open log file: "
                  << (requested_log_path.empty() ? "MultiDeviceWifiConfigDemo.log" : requested_log_path) << '\n';
        return 1;
    }
    if (!ConfigureLibraryLogOutput()) {
        LogWarning("Unable to configure OmniBle internal diagnostics for the log file.");
    }

    LogInfo("=== Multi-Device WiFi Configuration Demo ===");
    LogInfo("Log file path: " + g_log_path + ".");
    LogInfo("Diagnostics schema=wifi-io-v1, demo build=" __DATE__ " " __TIME__ ".");

    if (argc < 3) {
        LogInfo("Usage:");
        LogInfo("  Interactive: " + g_executable_name + " <ssid> <password>");
        LogInfo("  Stress test: " + g_executable_name + " <ssid> <password> <name1> [name2 ... nameN] "
                "[iterations] [iteration_interval_ms]");
        LogInfo("  Named stress options: --device <name> --iterations <count> "
                "--iteration-interval-ms <milliseconds>");
        LogInfo("  Logging: append --log-file <path> to either command.");
        LogInfo("Examples:");
        LogInfo("  " + g_executable_name + " \"MyNetwork\" \"password123\"");
        LogInfo("  " + g_executable_name + " \"MyNetwork\" \"password123\" \"WristCam-R_BM1H864008J\" "
                "10 5000");
        LogInfo("  " + g_executable_name + " \"MyNetwork\" \"password123\" \"ORB_AK8896100D3\" "
                "\"WristCam-L_BM2H864001Z\" \"WristCam-R_BM1H864008J\" 10 3000");
        LogInfo("  " + g_executable_name + " \"MyNetwork\" \"password123\" --device \"WristCam-R_BM1H864008J\" "
                "--iterations 10 --iteration-interval-ms 5000 "
                "--log-file multi_device_wifi.log");
        return 1;
    }

    const std::string wifi_ssid = argv[1];
    const std::string wifi_password = argv[2];
    bool stress_mode = false;
    std::vector<std::string> requested_device_names;
    uint32_t iterations = 1;
    uint32_t iteration_interval_ms = 3000;

    if (argc > 3) {
        stress_mode = true;
        if (!ParseStressArguments(argc, argv, &requested_device_names, &iterations,
                                  &iteration_interval_ms, &argument_error)) {
            LogError("Invalid stress-test arguments: " + argument_error);
            return 1;
        }
    }

    OmniBleScanSnapshot snapshot = nullptr;
    OmniBleStatus status = OMNIBLE_STATUS_OK;
    std::vector<OmniBleDeviceInfo> devices;
    size_t count = 0;
    if (stress_mode) {
        std::vector<SelectedDeviceIdentity> requested_identities;
        requested_identities.reserve(requested_device_names.size());
        for (const auto& name : requested_device_names) requested_identities.push_back({name, ""});

        constexpr uint32_t kMaxInitialScanRetries = 3;
        bool found_all = false;
        for (uint32_t retry = 0; retry <= kMaxInitialScanRetries; ++retry) {
            if (retry != 0) {
                LogInfo("Waiting 3000 ms before initial scan retry " + std::to_string(retry) + "/" +
                        std::to_string(kMaxInitialScanRetries) + ".");
                std::this_thread::sleep_for(std::chrono::seconds(3));
            }
            LogInfo("Scanning requested stress-test devices (attempt " + std::to_string(retry + 1) + "/" +
                    std::to_string(kMaxInitialScanRetries + 1) + ")...");
            OmniBleScanSnapshot fresh_snapshot = nullptr;
            status = omnible_create_scan_snapshot(static_cast<int>(kScanTimeoutMs), &fresh_snapshot);
            std::vector<OmniBleDeviceInfo> fresh_devices;
            if (status == OMNIBLE_STATUS_OK && ReadSnapshotDevices(fresh_snapshot, &fresh_devices)) {
                std::vector<size_t> missing;
                for (size_t i = 0; i < requested_identities.size(); ++i) {
                    size_t matched = 0;
                    if (!MatchSelectedDevice(fresh_devices, requested_identities[i], &matched)) missing.push_back(i);
                }
                if (missing.empty()) {
                    snapshot = fresh_snapshot;
                    devices = std::move(fresh_devices);
                    found_all = true;
                    break;
                }
                std::ostringstream missing_message;
                missing_message << "Initial scan attempt " << (retry + 1) << " did not find "
                                << missing.size() << " requested device(s):";
                for (size_t index : missing) missing_message << " \"" << requested_identities[index].name << "\"";
                LogWarning(missing_message.str());
            } else {
                LogWarning("Initial scan attempt " + std::to_string(retry + 1) +
                           " failed with status " + std::to_string(static_cast<int>(status)) + ".");
            }
            if (fresh_snapshot != nullptr) omnible_destroy_scan_snapshot(fresh_snapshot);
        }
        if (!found_all) {
            LogError("Requested stress-test devices are still missing after " +
                     std::to_string(kMaxInitialScanRetries) + " scan retries; aborting the stress test.");
            return 1;
        }
        count = devices.size();
    } else {
        status = omnible_create_scan_snapshot(static_cast<int>(kScanTimeoutMs), &snapshot);
        if (status != OMNIBLE_STATUS_OK || !ReadSnapshotDevices(snapshot, &devices)) {
            LogError("Scan failed with status " + std::to_string(static_cast<int>(status)) + ".");
            if (snapshot != nullptr) omnible_destroy_scan_snapshot(snapshot);
            return 1;
        }
        count = devices.size();
    }

    LogInfo("Found " + std::to_string(count) + " devices:");
    for (size_t i = 0; i < count; ++i) {
        const char* device_name = (devices[i].device_name[0] != '\0' ? devices[i].device_name : "<unnamed>");
        const char* device_address = (devices[i].device_address[0] != '\0' ? devices[i].device_address : "<no-address>");
        std::ostringstream message;
        message << "  [" << i << "] " << device_name << " [" << device_address << "] RSSI=" << devices[i].rssi
                << " dBm connectable=" << (devices[i].is_connectable ? "yes" : "no");
        LogInfo(message.str());
    }

    std::vector<size_t> selected;
    if (stress_mode) {
        LogInfo("Stress-test devices:");
        for (const std::string& requested_name : requested_device_names) {
            const auto found = std::find_if(devices.begin(), devices.end(), [&](const OmniBleDeviceInfo& device) {
                return device.is_connectable != 0 && std::string(device.device_name) == requested_name;
            });
            if (found == devices.end()) {
                LogError("Requested device not found or not connectable: " + requested_name);
                omnible_destroy_scan_snapshot(snapshot);
                return 1;
            }
            selected.push_back(static_cast<size_t>(std::distance(devices.begin(), found)));
            LogInfo("  \"" + requested_name + "\" -> index " + std::to_string(selected.back()));
        }
    } else {
        LogInfo("Enter connectable device indices to configure (space separated).");
        std::cout << "Selection: ";
        std::cout.flush();
        std::string input;
        std::getline(std::cin, input);

        {
            std::stringstream ss(input);
            size_t idx;
            while (ss >> idx) {
                if (idx < count && devices[idx].is_connectable != 0 &&
                    std::find(selected.begin(), selected.end(), idx) == selected.end()) {
                    selected.push_back(idx);
                }
            }
        }
    }

    if (selected.empty()) {
        LogWarning("No valid connectable devices selected.");
        omnible_destroy_scan_snapshot(snapshot);
        return 1;
    }

    // Record name/address identities so later iterations can re-match devices
    // after a rescan refreshes the snapshot (indices may change between scans).
    std::vector<SelectedDeviceIdentity> selected_identities;
    selected_identities.reserve(selected.size());
    for (size_t index : selected) {
        SelectedDeviceIdentity identity;
        identity.name = devices[index].device_name;
        identity.address = devices[index].device_address;
        selected_identities.push_back(identity);
    }

    const uint32_t effective_parallel_connections =
        static_cast<uint32_t>(std::min<size_t>(selected.size(), 5));
    std::ostringstream configuration_message;
    configuration_message << "Configuring " << selected.size() << " device(s) with SSID=\"" << wifi_ssid
                          << "\" and waiting up to 30000 ms for each IP (max parallel connections="
                          << effective_parallel_connections;
    if (stress_mode) {
        configuration_message << ", iterations=" << iterations << ", iteration interval=" << iteration_interval_ms
                              << " ms";
    }
    configuration_message << ')';
    if (iterations > 1) {
        configuration_message << ", rescanning before every iteration";
    }
    LogInfo(configuration_message.str());

    StressCollector collector;
    uint32_t failed_iterations = 0;
    bool scan_aborted = false;
    for (uint32_t iteration = 1; iteration <= iterations; ++iteration) {
        g_iteration = iteration;
        collector.current_iteration = iteration;
        if (iterations > 1) {
            Print("\n=== Iteration " + std::to_string(iteration) + "/" + std::to_string(iterations) + " ===");
        }

        if (iteration > 1) {
            // The startup scan already served iteration 1; every later iteration
            // re-discovers the devices first so address changes are picked up.
            Print("Rescanning devices before iteration " + std::to_string(iteration) + "...");
            if (!RescanSelectedDevices(kScanTimeoutMs, selected_identities, &snapshot, &selected)) {
                scan_aborted = true;
                LogError("Stress test stopped before iteration " + std::to_string(iteration) +
                         " because selected devices could not be found by scanning.");
                break;
            }
        }

        const auto batch_started_at = std::chrono::steady_clock::now();
        OmniBleBatchProvisionRequest request{};
        request.device_indices = selected.data();
        request.device_count = selected.size();
        request.ssid = wifi_ssid.c_str();
        request.password = wifi_password.c_str();
        std::vector<OmniBleBatchProvisionResult> batch_results(selected.size());
        size_t batch_result_count = batch_results.size();
        status = omnible_provision_wifi_batch(snapshot, &request, batch_results.data(), &batch_result_count,
                                               PrintBatchProgress, &collector);
        const auto batch_elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                          std::chrono::steady_clock().now() - batch_started_at)
                                          .count();

        // Fill in batch-level fields; the progress callback may not have created a
        // record at all if every device failed before reaching a terminal state.
        bool iteration_succeeded = false;
        size_t succeeded_devices = 0;
        {
            std::lock_guard<std::mutex> lock(collector.mutex);
            if (collector.iterations.empty() || collector.iterations.back().iteration != iteration) {
                IterationRecord record;
                record.iteration = iteration;
                collector.iterations.push_back(std::move(record));
            }
            IterationRecord& record = collector.iterations.back();
            record.batch_status = static_cast<int>(status);
            record.batch_elapsed_ms = batch_elapsed_ms;
            record.device_count = selected.size();
            succeeded_devices = SucceededAttemptCount(record);
            iteration_succeeded = IterationSucceeded(record);
        }
        if (!iteration_succeeded) {
            ++failed_iterations;
        }
        Print("Batch completed with status " + std::to_string(static_cast<int>(status)) + ", total_elapsed=" +
              std::to_string(batch_elapsed_ms) + " ms, devices succeeded=" + std::to_string(succeeded_devices) +
              "/" + std::to_string(selected.size()) + ".");

        if (iteration < iterations && iteration_interval_ms > 0) {
            Print("Waiting " + std::to_string(iteration_interval_ms) +
                  " ms before the next iteration for BLE disconnect cleanup.");
            std::this_thread::sleep_for(std::chrono::milliseconds(iteration_interval_ms));
        }
    }

    omnible_destroy_scan_snapshot(snapshot);

    if (stress_mode) {
        std::lock_guard<std::mutex> lock(collector.mutex);
        size_t succeeded_iterations = 0;
        size_t total_attempts = 0;
        size_t succeeded_attempts = 0;
        for (const IterationRecord& record : collector.iterations) {
            if (IterationSucceeded(record)) {
                ++succeeded_iterations;
            }
            total_attempts += record.attempts.size();
            succeeded_attempts += SucceededAttemptCount(record);
        }

        LogInfo("=== Stress Test Summary ===");
        LogInfo("Iterations succeeded: " + std::to_string(succeeded_iterations) + "/" +
                std::to_string(collector.iterations.size()) + " (device-level).");

        LogInfo("Per-iteration results:");
        for (const IterationRecord& record : collector.iterations) {
            std::ostringstream message;
            message << "  iteration=" << record.iteration << ": devices=" << SucceededAttemptCount(record) << "/"
                    << record.device_count << " batch_status=" << record.batch_status
                    << " elapsed=" << record.batch_elapsed_ms << " ms";
            if (!IterationSucceeded(record)) {
                message << " [FAILED]";
            }
            LogInfo(message.str());
        }

        const size_t failed_attempts = total_attempts - succeeded_attempts;
        LogInfo("Device attempts: total=" + std::to_string(total_attempts) + ", succeeded=" +
                std::to_string(succeeded_attempts) + ", failed=" + std::to_string(failed_attempts) + ".");
        if (failed_attempts > 0) {
            LogInfo("Failed attempts:");
            for (const IterationRecord& record : collector.iterations) {
                for (const DeviceAttemptRecord& attempt : record.attempts) {
                    if (attempt.succeeded) {
                        continue;
                    }
                    std::ostringstream message;
                    message << "  iteration=" << record.iteration << " \"" << attempt.device_name << "\" ["
                            << attempt.device_address << "] status=" << attempt.status
                            << " total=" << attempt.total_elapsed_ms << " ms";
                    if (!attempt.ip_address.empty()) {
                        message << " ip_address=" << attempt.ip_address;
                    }
                    if (!attempt.reason.empty()) {
                        message << " - " << attempt.reason;
                    }
                    LogInfo(message.str());
                }
            }
        }

        // Per-device aggregates, matched by address so renamed or re-addressed
        // devices still group correctly across rescans.
        struct DeviceAggregate {
            std::string name;
            std::string address;
            size_t attempts = 0;
            size_t succeeded = 0;
        };
        std::vector<DeviceAggregate> aggregates;
        for (const IterationRecord& record : collector.iterations) {
            for (const DeviceAttemptRecord& attempt : record.attempts) {
                DeviceAggregate* aggregate = nullptr;
                for (DeviceAggregate& candidate : aggregates) {
                    if (candidate.address == attempt.device_address) {
                        aggregate = &candidate;
                        break;
                    }
                }
                if (aggregate == nullptr) {
                    DeviceAggregate fresh;
                    fresh.name = attempt.device_name;
                    fresh.address = attempt.device_address;
                    aggregates.push_back(std::move(fresh));
                    aggregate = &aggregates.back();
                }
                ++aggregate->attempts;
                if (attempt.succeeded) {
                    ++aggregate->succeeded;
                }
            }
        }
        LogInfo("Per-device results:");
        for (const DeviceAggregate& aggregate : aggregates) {
            std::ostringstream message;
            message << "  \"" << aggregate.name << "\" [" << aggregate.address << "]: attempts="
                    << aggregate.attempts << ", succeeded=" << aggregate.succeeded << ", failed="
                    << (aggregate.attempts - aggregate.succeeded) << ".";
            LogInfo(message.str());
        }
    }
    return !scan_aborted && failed_iterations == 0 ? 0 : 1;
}
