#include "libobsensor/h/OmniBle.h"
#include "protocol/BleProtocolCodec.h"
#include "diagnostics/DiagnosticLogFile.h"
#include "diagnostics/ProvisioningDiagnostics.h"
#include "session/OperationBudget.h"
#include "session/PlatformBridge.h"
#include "session/SharedMutex.h"
#include "../../../../src/omnible/OmniBlePropertyProtocol.hpp"
#include "../../../../src/omnible/OmniBlePropertyExecutor.hpp"
#include "../../../../src/omnible/OmniBlePropertyService.hpp"
#include "../../../../src/omnible/OmniBleVendorDataPort.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>

#if defined(__ANDROID__)
#include <android/log.h>
#endif
#include <cstring>
#include <ctime>
#include <future>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <sstream>
#include <set>

#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif


#if defined(__ANDROID__)
#include <jni.h>
// Native Android: the self-developed bridge (compiled into the SDK OmniBle library)
// registers its own JavaVM from nativeInitializeBridge(context) and reports
// readiness through AndroidBridgeAvailable().
#include "OmniBleAndroidBridge.h"
#endif

#if defined(__APPLE__)
#include "fallback/AppleBluetoothDiagnostics.h"
#include "platform/apple/CoreBluetoothBackend.h"
#endif

namespace {

// The self-developed platform bridge keeps the baseline vocabulary; every
// operation is routed through IBleBackend / IBlePeripheral.
using ApiPeripheral = omnible::vendor::Peripheral;
using ApiAdapter = omnible::vendor::Adapter;

/* Every platform operation reads this library's own thread-local budget. There
 * is no second budget domain any more: the Windows backend moved behind
 * IBlePeripheral, so a single scope is sufficient. */
class ApiOperationBudget {
public:
    explicit ApiOperationBudget(std::chrono::steady_clock::time_point deadline) : own_(deadline) {}

private:
    omnible::ble::ScopedOperationBudget own_;
};

class ApiCleanupBudget {
public:
    ApiCleanupBudget() = default;

private:
    omnible::ble::ScopedCleanupBudget own_;
};

// Fails with this library's own timeout error so the public error mapping only
// ever sees BleError.
void CheckApiOperationBudget() {
    if (omnible::ble::OperationBudget::Expired()) {
        throw omnible::ble::BleError(omnible::ble::ErrorCode::Timeout, "BLE operation deadline expired.");
    }
}

constexpr int kDefaultScanTimeoutMs = 5000;
constexpr int kDefaultNotificationTimeoutMs = 5000;
constexpr int kDefaultPollReadTimeoutMs = 10000;
constexpr int kReadPollIntervalMs = 100;
constexpr int kDefaultBatchIpWaitTimeoutMs = 30000;
constexpr int kBatchIpRequestTimeoutMs = 5000;
/* Extra direct-connection attempts after the first attempt. A library constant,
 * not a request field, so a batch cannot trade reliability for a shorter run. */
constexpr uint32_t kBatchConnectionRetryCount = 3;
/* Simultaneous connection/A001 setup workers per batch. Devices beyond the
 * worker count are queued and start as earlier workers free up. Linux runs the
 * BlueZ backend one device at a time, so the batch clamps to a single worker. */
#if defined(__linux__) && !defined(__ANDROID__)
constexpr size_t kBatchMaxWorkers = 1;
#else
constexpr size_t kBatchMaxWorkers = 5;
#endif
/* The requested worker count is clamped to the platform default so callers
 * cannot raise it above what the BLE stack can sustain. A value of 0 keeps
 * the default (Linux 1, all other platforms 5). */
inline size_t ResolveBatchConnectionLimit(size_t requested) {
    if (requested == 0 || requested > kBatchMaxWorkers) return kBatchMaxWorkers;
    return requested;
}
/* Stagger direct GATT connect attempts so concurrent workers do not exceed the
 * Android BLE stack's simultaneous-connection ceiling. The first worker starts
 * immediately; each subsequent worker waits one step so the stack has a window
 * to accept each connection before the next one arrives. The step is only
 * applied on Android, where the direct-connect slot limit is the bottleneck. */
#if defined(__ANDROID__)
constexpr uint32_t kBatchConnectStaggerBaseMs = 80;
#elif defined(_WIN32)
/* Windows drives every device through one shared MTA thread and lets the
 * controller arbitrate a single set of connection slots, so simultaneous
 * direct connects make each device wait on the others. Spreading the starts
 * by a small step lets one device finish its acquire/discovery hand-off
 * before the next one asks for the radio, which shortens the whole batch. */
constexpr uint32_t kBatchConnectStaggerBaseMs = 80;
#else
constexpr uint32_t kBatchConnectStaggerBaseMs = 0;
#endif
/* A device that just accepted A001 still has to join the Wi-Fi network before
 * an A002 query can return anything but "provisioning". A settle delay before
 * the first query keeps that dead poll off the air; it runs inside the IP wait
 * window, so the cutoff for starting queries does not move. */
constexpr uint32_t kBatchIpInitialQueryDelayMs = 3000;
/* Transient ATT read failures (link-level ETIMEDOUT under airtime contention)
 * are retried a bounded number of times before the failure is reported. A dead
 * link keeps failing fast, so this adds latency only where a retry can help. */
constexpr uint32_t kLinuxDirectReadRetryCount = 2;
constexpr int kLinuxDirectReadRetryDelayMs = 100;
/* A002 polling cadence while a device reports "provisioning": back off to keep
 * a batch of devices from saturating the adapter with simultaneous reads. */
constexpr uint32_t kBatchIpPollBackoffMinMs = 200;
constexpr uint32_t kBatchIpPollBackoffMaxMs = 1000;
constexpr uint32_t kBatchIpPollStaggerStepMs = 35;
constexpr uint32_t kBatchIpDeviceSwitchDelayMs = 100;
constexpr uint32_t kDefaultProtocolResponseTimeoutMs = 5000;
constexpr uint32_t kDefaultProtocolPollIntervalMs = 100;
/* Windows GATT discovery failures usually clear once the stack settles, so the
 * pause between batch connect attempts grows instead of hammering immediately. */
constexpr uint32_t kBatchConnectRetryBackoffBaseMs = 250;
constexpr uint32_t kBatchConnectRetryBackoffMaxMs = 2000;
/* A link that survives connect() can still die before the first protocol
 * exchange ("Bluetooth socket was closed" on the first A001). One read on the
 * fixed protocol characteristic right after connect verifies the link while the
 * batch retry machinery can still recover from it. */
constexpr int kBatchLinkProbeTimeoutMs = 2000;
/* A connect retry that reuses a stale snapshot entry can spend a full connect
 * timeout on a device that stopped advertising. A short rescan before each retry
 * confirms the device is still present and fails the retry fast when it is not. */
constexpr int kBatchRetryRescanTimeoutMs = 1500;
/* A device that misses this many consecutive retry rescans is treated as gone:
 * further connect attempts only stall the batch, and each request may re-wedge
 * a peer that stopped advertising behind a stale controller-side link. One
 * missed window stays tolerated, because a weak-signal device can fall outside
 * a single scan while still being connectable at its known address. */
constexpr uint32_t kBatchConnectAbortMissingScans = 2;
#if defined(__APPLE__)
constexpr int kAppleBluetoothAuthorizationRetryCount = 50;
constexpr int kAppleBluetoothAuthorizationRetryDelayMs = 100;
#endif
constexpr char kWifiConfigCommandId[] = "A001";
constexpr char kRequestIpCommandId[] = "A002";
constexpr char kWifiScanCommandId[] = "A003";
constexpr char kA004CommandId[] = "A004";
constexpr char kFixedProtocolServiceUuid[] = "0000ffe0-0000-1000-8000-00805f9b34fb";
constexpr char kFixedProtocolCharacteristicUuid[] = "0000ff03-0000-1000-8000-00805f9b34fb";
constexpr char kA003NotifyCharacteristicUuid[] = "0000ff07-0000-1000-8000-00805f9b34fb";
constexpr char kA004CharacteristicUuid[] = "0000ff06-0000-1000-8000-00805f9b34fb";
// Dedicated BLE Property Channel UUIDs. These are intentionally separate
// from every legacy protocol channel UUID below.
constexpr char kPropertyServiceUuid[] = "4b839700-1ee2-4f5d-96f4-312b105b12f9";
constexpr char kPropertyRequestCharacteristicUuid[] = "4b839701-1ee2-4f5d-96f4-312b105b12f9";
constexpr char kPropertyResponseCharacteristicUuid[] = "4b839702-1ee2-4f5d-96f4-312b105b12f9";
constexpr int kPropertyReadTimeoutMs = 15000;
constexpr int kPropertyReadRetryIntervalMs = 100;
constexpr uint8_t kA004WristBluetoothSyncType = 0x01;
constexpr size_t kProtocolCommandIdLength = 4;
constexpr size_t kWifiConfigRequestLength =
    kProtocolCommandIdLength + OMNIBLE_WIFI_SSID_FIELD_LENGTH + OMNIBLE_WIFI_PASSWORD_FIELD_LENGTH;
constexpr size_t kWifiConfigResponseLength =
    kProtocolCommandIdLength + 1 + OMNIBLE_WIFI_REASON_FIELD_LENGTH;
constexpr size_t kRequestIpRequestLength = kProtocolCommandIdLength;
constexpr size_t kRequestIpResponseLength = kProtocolCommandIdLength + 1 + OMNIBLE_IP_FIELD_LENGTH;
constexpr int kDefaultWifiScanTimeoutMs = 12000;
constexpr int kWifiScanNextFragmentTimeoutMs = 1000;
constexpr size_t kWifiScanFrameHeaderLength = 15;
constexpr size_t kWifiScanFrameMaxLength = 509;
constexpr uint16_t kWifiScanTotalPayloadMaxLength = 8415;
static_assert(OMNIBLE_A003_REQUEST_LENGTH ==
                  kProtocolCommandIdLength + 2 + 2 + OMNIBLE_A003_PREFIX_FIELD_LENGTH,
              "A003 request must contain the command, scan time, fragment size, and prefix fields");
#if defined(_WIN32)
/* A link that survives connect() can still die while the first GATT exchange
 * is prepared, so Windows samples the connection a few times before reporting
 * success. The native backend reports the platform connection status directly,
 * so polling is cheap and does not restart the operation budget. */
// Adaptive stability probe: the fast path confirms the link with a couple of
// short polls, and only a device that blinks shows up in the fallback window.
constexpr int kWindowsConnectionStabilityFastChecks = 2;
constexpr int kWindowsConnectionStabilityCheckDelayMs = 50;
constexpr int kWindowsConnectionStabilitySlowChecks = 5;
constexpr int kWindowsConnectionStabilitySlowDelayMs = 100;
#endif
constexpr auto kRecentScanReuseWindow = std::chrono::seconds(30);
constexpr size_t kNoSnapshotDeviceIndex = std::numeric_limits<size_t>::max();
std::atomic<uint64_t> g_diagnostic_session_id{1};
std::atomic<uint64_t> g_diagnostic_batch_id{1};

struct DiscoveredPeripheral {
    ApiAdapter adapter;
    ApiPeripheral peripheral;
};

struct ScanSnapshot {
    std::mutex mutex;
    std::vector<DiscoveredPeripheral> discovered;
    std::vector<bool> leased;
    std::vector<uint32_t> missing_scans;
    std::vector<std::chrono::steady_clock::time_point> last_seen;
    // Retry-rescan cache. It lives with the snapshot so the retained peripheral
    // handles are released by omnible_destroy_scan_snapshot() instead of being held
    // for the whole process lifetime and shared between unrelated batches.
    std::vector<DiscoveredPeripheral> rescan_cache;
    std::chrono::steady_clock::time_point last_rescan{};
};

struct ScanSnapshotHandle {
    std::shared_ptr<ScanSnapshot> snapshot;
};

enum class IpFrameKind { None, Ip, StaleAccepted, StaleFailure, Malformed };

std::mutex g_snapshot_address_mutex;
std::set<std::string> g_snapshot_active_addresses;
#if defined(_WIN32)
omnible::ble::SharedMutex g_windows_scan_connect_mutex;
#endif

struct Session {
    std::mutex mutex;
    omnible::ble::BackendPtr backend;  // Created lazily; C API creation does not touch a radio.
    const uint64_t diagnostic_session_id = g_diagnostic_session_id.fetch_add(1);
    uint64_t diagnostic_batch_id = 0;
    uint64_t diagnostic_request_id = 0;
    uint64_t diagnostic_ip_query = 0;
    ApiAdapter adapter;
    ApiPeripheral peripheral;
    std::string last_error;
    OmniBleProtocolChannelConfig protocol_config{};
    bool protocol_configured = false;
    uint16_t next_request_id = 1;
    uint16_t next_property_request_id = 1;
    std::vector<DiscoveredPeripheral> recent_scan_results;
    std::chrono::steady_clock::time_point recent_scan_timestamp{};
    std::shared_ptr<ScanSnapshot> active_snapshot;
    size_t active_snapshot_device_index = kNoSnapshotDeviceIndex;
    std::string active_snapshot_address;
    IpFrameKind ip_frame_kind = IpFrameKind::None;
    OmniBleWifiConfigResponse stale_wifi_response{};
    // Session-level GATT service cache. The backend enumerates services once per
    // connection; every later read/write/notify reuses this snapshot instead of
    // paying another enumeration round trip on the shared Windows MTA thread.
    std::vector<omnible::ble::ServiceInfo> cached_services;
    bool cached_services_valid = false;
};

struct NotificationWaitState {
    std::mutex mutex;
    std::condition_variable cv;
    bool received = false;
    size_t notification_count = 0;
    std::vector<uint8_t> payload;
    std::vector<std::vector<uint8_t>> extra_payloads;
};

Session* AsSession(OmniBleHandle handle) {
    return static_cast<Session*>(handle);
}

ScanSnapshotHandle* AsScanSnapshotHandle(OmniBleScanSnapshot snapshot) {
    return static_cast<ScanSnapshotHandle*>(snapshot);
}

std::string TrimCopy(const char* text) {
    if (text == nullptr) {
        return {};
    }

    std::string value(text);
    auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::string NormalizeLower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

std::string NormalizeAddress(std::string value) {
    std::string normalized;
    normalized.reserve(value.size());

    for (unsigned char ch : value) {
        if (std::isxdigit(ch)) {
            normalized.push_back(static_cast<char>(std::toupper(ch)));
        }
    }

    return normalized;
}

bool IsTruthyEnvValue(const char* value) {
    if (value == nullptr) {
        return false;
    }

    const std::string normalized = NormalizeLower(TrimCopy(value));
    return !normalized.empty() && normalized != "0" && normalized != "false" && normalized != "off" &&
           normalized != "no";
}

#if defined(__APPLE__)
const char* AppleBluetoothAuthorizationToString(::OmniBle::ApplePlatform::BluetoothAuthorization authorization) {
    using ::OmniBle::ApplePlatform::BluetoothAuthorization;

    switch (authorization) {
        case BluetoothAuthorization::NotDetermined:
            return "not_determined";
        case BluetoothAuthorization::Restricted:
            return "restricted";
        case BluetoothAuthorization::Denied:
            return "denied";
        case BluetoothAuthorization::AllowedAlways:
            return "allowed_always";
        case BluetoothAuthorization::Unknown:
        default:
            return "unknown";
    }
}

const char* AppleBluetoothManagerStateToString(::OmniBle::ApplePlatform::BluetoothManagerState state) {
    using ::OmniBle::ApplePlatform::BluetoothManagerState;

    switch (state) {
        case BluetoothManagerState::Unknown:
            return "unknown";
        case BluetoothManagerState::Resetting:
            return "resetting";
        case BluetoothManagerState::Unsupported:
            return "unsupported";
        case BluetoothManagerState::Unauthorized:
            return "unauthorized";
        case BluetoothManagerState::PoweredOff:
            return "powered_off";
        case BluetoothManagerState::PoweredOn:
            return "powered_on";
        default:
            return "unknown";
    }
}

std::string BuildAppleBluetoothUnavailableMessage() {
    using ::OmniBle::ApplePlatform::BluetoothAuthorization;
    using ::OmniBle::ApplePlatform::BluetoothManagerState;

    const auto diagnostics = ::OmniBle::ApplePlatform::QueryBluetoothAvailabilityDiagnostics();

    std::ostringstream details;
    details << "CoreBluetooth authorization="
            << AppleBluetoothAuthorizationToString(diagnostics.authorization)
            << ", state=" << AppleBluetoothManagerStateToString(diagnostics.state) << ".";

    switch (diagnostics.authorization) {
        case BluetoothAuthorization::NotDetermined:
            return "Bluetooth access has not been granted to this executable yet. This build already embeds "
                   "NSBluetoothAlwaysUsageDescription, so if macOS still does not prompt, the remaining cause is "
                   "usually TCC attribution or code-signing rather than a missing Info.plist key. " +
                   details.str();
        case BluetoothAuthorization::Restricted:
            return "Bluetooth access is restricted by system policy for this executable. " + details.str();
        case BluetoothAuthorization::Denied:
            return "Bluetooth access is denied for this executable. Enable it in System Settings > Privacy & "
                   "Security > Bluetooth, then run the scan again. " +
                   details.str();
        case BluetoothAuthorization::AllowedAlways:
        case BluetoothAuthorization::Unknown:
        default:
            break;
    }

    switch (diagnostics.state) {
        case BluetoothManagerState::Resetting:
            return "Bluetooth is temporarily resetting on this Mac. Wait a moment and try again. " + details.str();
        case BluetoothManagerState::Unsupported:
            return "Bluetooth Low Energy is unsupported on this Mac. " + details.str();
        case BluetoothManagerState::Unauthorized:
            return "CoreBluetooth reported this executable as unauthorized. This build already embeds "
                   "NSBluetoothAlwaysUsageDescription, so if no prompt appears the remaining cause is usually TCC "
                   "attribution or code-signing rather than a missing Info.plist key. " +
                   details.str();
        case BluetoothManagerState::PoweredOff:
            return "Bluetooth is powered off on this Mac. " + details.str();
        case BluetoothManagerState::PoweredOn:
            return "Bluetooth is powered on, but CoreBluetooth still refused access for this executable. " +
                   details.str();
        case BluetoothManagerState::Unknown:
        default:
            return "Bluetooth availability could not be determined yet for this executable. This build already "
                   "embeds NSBluetoothAlwaysUsageDescription, so if the state remains unresolved the remaining "
                   "cause is usually TCC attribution or code-signing rather than a missing Info.plist key. " +
                   details.str();
    }
}

bool ShouldRetryAppleBluetoothAuthorization(::OmniBle::ApplePlatform::BluetoothAvailabilityDiagnostics diagnostics) {
    using ::OmniBle::ApplePlatform::BluetoothAuthorization;
    using ::OmniBle::ApplePlatform::BluetoothManagerState;

    if (diagnostics.authorization == BluetoothAuthorization::NotDetermined) {
        return true;
    }

    return diagnostics.state == BluetoothManagerState::Unknown ||
           diagnostics.state == BluetoothManagerState::Resetting ||
           diagnostics.state == BluetoothManagerState::Unauthorized;
}

bool WaitForAppleBluetoothAuthorizationIfNeeded(omnible::ble::IBleBackend& backend) {
    for (int attempt = 0; attempt < kAppleBluetoothAuthorizationRetryCount; ++attempt) {
        if (backend.BluetoothAvailable(omnible::vendor::CurrentOperationContext())) {
            return true;
        }

        if (!ShouldRetryAppleBluetoothAuthorization(
                ::OmniBle::ApplePlatform::QueryBluetoothAvailabilityDiagnostics())) {
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(kAppleBluetoothAuthorizationRetryDelayMs));
    }

    return backend.BluetoothAvailable(omnible::vendor::CurrentOperationContext());
}
#endif

bool HasPeripheralName(ApiPeripheral& peripheral) {
    try {
        return !TrimCopy(peripheral.identifier().c_str()).empty();
    } catch (...) {
    }

    return false;
}

bool ShouldFilterUnnamedScanResults() {
    // Match the legacy Android BLE behavior: unnamed advertisements are
    // hidden by default, while applications can explicitly opt in to all
    // advertisements through OMNIBLE_ALLOW_UNNAMED_SCAN_RESULTS.
    return !IsTruthyEnvValue(std::getenv("OMNIBLE_ALLOW_UNNAMED_SCAN_RESULTS"));
}

void FilterUnnamedScanResults(std::vector<DiscoveredPeripheral>* discovered) {
    if (discovered == nullptr) {
        return;
    }

    discovered->erase(std::remove_if(discovered->begin(), discovered->end(),
                                     [](DiscoveredPeripheral& entry) {
                                         return !HasPeripheralName(entry.peripheral);
                                     }),
                      discovered->end());
}

#if defined(__ANDROID__)
void ConfigureAndroidBackendOnce() {
    // The self-developed Android backend owns its connection policy.
}
#endif

// Single owner for every diagnostic switch. The getters, the setters and the
// log writer must all observe the same instance; splitting these across
// function-local statics made omnible_enable_diagnostics() flip a copy that the
// logging paths never read.
struct DiagnosticState {
    std::atomic<bool> logging_enabled{false};
    std::atomic<bool> trace_enabled{false};
    std::mutex path_mutex;
    std::string log_file_path;
};

std::string DefaultDiagnosticLogPath() {
#if defined(__ANDROID__)
    return "/sdcard/3DCamera/Log/OmniBle.log";
#else
    return "Log/OmniBle.log";
#endif
}

void EnsureDefaultDiagnosticLogDirectory() {
#if defined(__ANDROID__)
    (void)::mkdir("/sdcard/3DCamera", 0777);
    (void)::mkdir("/sdcard/3DCamera/Log", 0777);
#elif defined(_WIN32)
    (void)::_mkdir("Log");
#else
    (void)::mkdir("Log", 0777);
#endif
}

DiagnosticState& LogState() {
    // Intentionally leaked: logging may still run during static destruction.
    static DiagnosticState* state = []() {
        auto* initial = new DiagnosticState();
        // Diagnostics are enabled by default so every BLE transaction has a
        // file-backed record available for field debugging. Applications can
        // disable them explicitly through omnible_enable_diagnostics().
        initial->logging_enabled.store(true, std::memory_order_relaxed);
        initial->trace_enabled.store(IsTruthyEnvValue(std::getenv("OMNIBLE_TRACE")),
                                     std::memory_order_relaxed);
        const char* path = std::getenv("OMNIBLE_LOG_FILE");
        if (path != nullptr) {
            initial->log_file_path = path;
        }
        if (initial->log_file_path.empty()) {
            initial->log_file_path = DefaultDiagnosticLogPath();
        }
        return initial;
    }();
    return *state;
}

std::string DiagnosticLogFilePath() {
    DiagnosticState& state = LogState();
    std::lock_guard<std::mutex> guard(state.path_mutex);
    return state.log_file_path;
}

void SetDiagnosticLogFilePath(const std::string& path) {
    DiagnosticState& state = LogState();
    std::lock_guard<std::mutex> guard(state.path_mutex);
    state.log_file_path = path;
}

bool IsDiagnosticLoggingEnabled() {
    return LogState().logging_enabled.load(std::memory_order_relaxed);
}

bool IsTraceLoggingEnabled() {
    return LogState().trace_enabled.load(std::memory_order_relaxed);
}

void SetDiagnosticLoggingEnabled(bool value) {
    LogState().logging_enabled.store(value, std::memory_order_relaxed);
}

void SetTraceLoggingEnabled(bool value) {
    LogState().trace_enabled.store(value, std::memory_order_relaxed);
}

void WriteDiagnosticLogLine(const char* phase, const std::string& message) {
    using namespace std::chrono;
    const auto now_sys = system_clock::now();
    const auto now_ms = duration_cast<milliseconds>(now_sys.time_since_epoch()).count();
    const std::time_t now_c = system_clock::to_time_t(now_sys);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &now_c);
#else
    localtime_r(&now_c, &tm);
#endif
    std::ostringstream line;
    line << "[OmniBle][" << std::put_time(&tm, "%Y-%m-%d %H:%M:%S") << '.'
         << std::setfill('0') << std::setw(3) << static_cast<long long>(now_ms % 1000)
         << "][" << (phase != nullptr ? phase : "log") << "] "
         << message;
    const std::string text = line.str();

    std::fprintf(stderr, "%s\n", text.c_str());
    std::fflush(stderr);

#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_DEBUG, "OmniBle", "%s", text.c_str());
#endif

    // Read the path from the shared state rather than the environment: another
    // thread may be mutating the process environment at the same time.
    const std::string log_file_path = DiagnosticLogFilePath();
    if (!log_file_path.empty()) {
        EnsureDefaultDiagnosticLogDirectory();
        ::OmniBle::Diagnostics::AppendLogLine(log_file_path, text);
    }
}

void DiagnosticLog(const char* phase, const std::string& message) {
    if (!IsDiagnosticLoggingEnabled()) {
        return;
    }

    WriteDiagnosticLogLine(phase, message);
}

void DiagnosticTrace(const char* phase, const std::string& message) {
    if (!IsTraceLoggingEnabled()) {
        return;
    }

    WriteDiagnosticLogLine(phase, message);
}

// The native backend writes directly through this library's diagnostics, so
// there is no upstream logger to bridge.
void ConfigureOmniBleDiagnosticLogging() {}

template <typename Builder>
void DiagnosticLogLazy(const char* phase, Builder&& builder) {
    // Lazy records describe protocol/batch progress, so both diagnostic logging
    // and trace logging have to unblock them; gating on trace alone made
    // OMNIBLE_DEBUG produce no output from the ~90 lazy call sites.
    if (!IsTraceLoggingEnabled() && !IsDiagnosticLoggingEnabled()) {
        return;
    }

    if (IsTraceLoggingEnabled()) {
        DiagnosticTrace(phase, builder());
    } else {
        DiagnosticLog(phase, builder());
    }
}


void SetError(Session& session, std::string message);
void ClearError(Session& session);
bool CopyBufferToOutput(Session& session, const void* source, size_t source_size, uint8_t** data, size_t* data_size,
                        const char* failure_message);
std::vector<omnible::ble::ServiceInfo> QueryServicesWithRetry(ApiPeripheral& peripheral,
                                                       const std::string* required_service_uuid = nullptr);
const std::vector<omnible::ble::ServiceInfo>& CachedSessionServices(Session& session,
                                                              const std::string* required_service_uuid = nullptr);
void InvalidateSessionServices(Session& session);
bool IsPeripheralReadyWithRetry(ApiPeripheral& peripheral);
bool IsPeripheralStableAfterConnect(ApiPeripheral& peripheral);
std::string DescribePeripheralStateForLog(ApiPeripheral& peripheral);

void SetError(Session& session, std::string message) {
    DiagnosticLog("set-error", message);
    session.last_error = std::move(message);
}

void ClearError(Session& session) {
    session.last_error.clear();
}

void ReleaseSnapshotLeaseUnlocked(Session& session) {
    if (session.active_snapshot != nullptr && session.active_snapshot_device_index != kNoSnapshotDeviceIndex) {
        std::lock_guard<std::mutex> guard(session.active_snapshot->mutex);
        if (session.active_snapshot_device_index < session.active_snapshot->leased.size()) {
            session.active_snapshot->leased[session.active_snapshot_device_index] = false;
        }
    }
    if (!session.active_snapshot_address.empty()) {
        std::lock_guard<std::mutex> guard(g_snapshot_address_mutex);
        g_snapshot_active_addresses.erase(session.active_snapshot_address);
        session.active_snapshot_address.clear();
    }
    session.active_snapshot.reset();
    session.active_snapshot_device_index = kNoSnapshotDeviceIndex;
}

void CopyStringToBuffer(const std::string& text, char* buffer, size_t buffer_size) {
    if (buffer == nullptr || buffer_size == 0) {
        return;
    }

    const size_t copy_size = std::min(buffer_size - 1, text.size());
    std::memcpy(buffer, text.data(), copy_size);
    buffer[copy_size] = '\0';
}

template <size_t N>
void CopyStringToFixed(const std::string& text, char (&buffer)[N]) {
    static_assert(N > 0, "Buffer must contain at least one byte");
    std::memset(buffer, 0, N);
    const size_t copy_size = std::min(N - 1, text.size());
    std::memcpy(buffer, text.data(), copy_size);
}

bool IsRecentScanReusable(const Session& session) {
    if (session.recent_scan_results.empty()) {
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    return session.recent_scan_timestamp != std::chrono::steady_clock::time_point{} &&
           now - session.recent_scan_timestamp <= kRecentScanReuseWindow;
}

void StoreRecentScanResults(Session& session, std::vector<DiscoveredPeripheral> discovered) {
    session.recent_scan_results = std::move(discovered);
    session.recent_scan_timestamp = std::chrono::steady_clock::now();
}

void CopyDeviceInfo(const omnible::ble::DeviceInfo& device, OmniBleDeviceInfo* item) {
    if (item == nullptr) {
        throw std::invalid_argument("item must not be null");
    }

    OmniBleDeviceInfo value{};
    CopyStringToFixed(device.name, value.device_name);
    CopyStringToFixed(device.address, value.device_address);
    value.rssi = device.rssi;
    value.is_connectable = device.connectable ? 1 : 0;
    *item = value;
}

void CopyPeripheralToDeviceInfo(ApiPeripheral& peripheral, OmniBleDeviceInfo* item) {
    CopyDeviceInfo(peripheral.info(), item);
}

void DispatchScanResultCallback(const omnible::ble::DeviceInfo& device, bool filter_unnamed,
                                OmniBleScanResultCallback callback, OmniBleScanEventType event_type,
                                void* user_data) {
    if (callback == nullptr) {
        return;
    }

    try {
        if (filter_unnamed && TrimCopy(device.name.c_str()).empty()) {
            return;
        }

        OmniBleDeviceInfo item{};
        CopyDeviceInfo(device, &item);
        callback(&item, event_type, user_data);
    } catch (const std::exception& ex) {
        DiagnosticTrace("scan", std::string("realtime scan callback dispatch failed: ") + ex.what());
    } catch (...) {
        DiagnosticTrace("scan", "realtime scan callback dispatch failed with a non-standard exception.");
    }
}

bool IsConnectedUnlocked(Session& session) {
    return session.peripheral.initialized() && session.peripheral.is_connected();
}

bool IsRuntimeReady(Session& session) {
#if !defined(__ANDROID__)
    (void)session;
#endif
#if defined(__ANDROID__)
    // Native Android: the JNI bridge registers itself when the Kotlin wrapper
    // calls OmniBleNative.initialize(context); scan/connect report availability
    // through the bridge's own state. That state is false both when the bridge
    // was never registered and when the adapter exists but is switched off, so
    // the message names both rather than sending the reader after the wrong one.
    if (!omnible::ble::AndroidBridgeAvailable()) {
        SetError(session,
                 std::string("Android BLE is not available. If OmniBleNative.initialize(context) has already "
                             "been called, Bluetooth is switched off or has no adapter; enable Bluetooth "
                             "and retry."));
        return false;
    }
    ConfigureAndroidBackendOnce();
#endif
    return true;
}

void ResetPeripheralUnlocked(Session& session) {
    session.peripheral = ApiPeripheral();
    session.adapter = ApiAdapter();
    InvalidateSessionServices(session);
    ReleaseSnapshotLeaseUnlocked(session);
}

OmniBleStatus DisconnectUnlocked(Session& session) {
    if (!session.peripheral.initialized()) {
        ResetPeripheralUnlocked(session);
        ClearError(session);
        return OMNIBLE_STATUS_OK;
    }

    // A failed connection or a dropped link may still own native GATT resources.
    // Always let the backend clean them up instead of gating on link state.
    session.peripheral.disconnect();
    ResetPeripheralUnlocked(session);
    ClearError(session);
    return OMNIBLE_STATUS_OK;
}

OmniBleStatus MapBackendError(const omnible::ble::BleError& error) {
    using omnible::ble::ErrorCode;
    switch (error.code()) {
        case ErrorCode::InvalidArgument: return OMNIBLE_STATUS_INVALID_ARGUMENT;
        case ErrorCode::BluetoothUnavailable: return OMNIBLE_STATUS_BLUETOOTH_UNAVAILABLE;
        case ErrorCode::AdapterNotFound: return OMNIBLE_STATUS_ADAPTER_NOT_FOUND;
        case ErrorCode::DeviceNotFound: return OMNIBLE_STATUS_DEVICE_NOT_FOUND;
        case ErrorCode::NotConnected: return OMNIBLE_STATUS_NOT_CONNECTED;
        case ErrorCode::Timeout: return OMNIBLE_STATUS_TIMEOUT;
        default: return OMNIBLE_STATUS_OPERATION_FAILED;
    }
}

// The public mapping understands this library's own BleError and the baseline
// business exceptions only. Every platform implementation translates its native
// failures into BleError at the IBleBackend boundary, so no third-party exception
// type reaches this function.
OmniBleStatus MapException(Session& session, const std::exception& ex) {
    DiagnosticLogLazy("exception", [&]() {
        return std::string("MapException: ") + ex.what() + ", state=" + DescribePeripheralStateForLog(session.peripheral);
    });
    SetError(session, ex.what());
    if (const auto* error = dynamic_cast<const omnible::ble::BleError*>(&ex)) return MapBackendError(*error);

#if defined(__ANDROID__)
    // The baseline Android bridge reports a disabled radio and a missing scanner
    // through the message text of a plain exception rather than a typed error.
    const std::string error_message = ex.what();
    if (error_message.rfind("Android Bluetooth is disabled or unavailable.", 0) == 0 ||
        error_message.rfind("Android Bluetooth LE scanner is unavailable.", 0) == 0) {
        return OMNIBLE_STATUS_BLUETOOTH_UNAVAILABLE;
    }
#endif

    return OMNIBLE_STATUS_OPERATION_FAILED;
}

OmniBleStatus MapExceptionWithContext(Session& session, const std::exception& ex, const char* context) {
    const char* prefix = context != nullptr ? context : "";
    DiagnosticLogLazy("exception", [&]() {
        return std::string("MapExceptionWithContext: ") + prefix + ex.what() + ", state=" +
               DescribePeripheralStateForLog(session.peripheral);
    });
    SetError(session, std::string(prefix) + ex.what());
    if (const auto* error = dynamic_cast<const omnible::ble::BleError*>(&ex)) return MapBackendError(*error);

    return OMNIBLE_STATUS_OPERATION_FAILED;
}

OmniBleStatus ValidateConnected(Session& session) {
    if (!IsRuntimeReady(session)) {
        return OMNIBLE_STATUS_OPERATION_FAILED;
    }
    if (!session.peripheral.initialized()) {
        const std::string detail = DescribePeripheralStateForLog(session.peripheral);
        DiagnosticLogLazy("validate-connected", [&]() { return "failed, state=" + detail; });
        SetError(session, "No BLE peripheral is currently connected. State: " + detail);
        return OMNIBLE_STATUS_NOT_CONNECTED;
    }

    if (!IsPeripheralReadyWithRetry(session.peripheral)) {
        const std::string detail = DescribePeripheralStateForLog(session.peripheral);
        DiagnosticLogLazy("validate-connected", [&]() { return "failed, state=" + detail; });
        SetError(session, "No BLE peripheral is currently connected. State: " + detail);
        return OMNIBLE_STATUS_NOT_CONNECTED;
    }

#if defined(_WIN32)
    DiagnosticTrace("validate-connected", "Windows fast-path skipped eager service enumeration");
#elif defined(__linux__) && !defined(__ANDROID__)
    // The native Linux backend already verified the fixed protocol
    // characteristic in Connect() and resolves any other handle lazily, so a
    // full GATT walk here only adds latency to every connect.
    DiagnosticTrace("validate-connected",
                    "Linux direct-ATT fast-path skipped eager service enumeration");
#else
    (void)CachedSessionServices(session);
#endif
    DiagnosticLogLazy("validate-connected",
                      [&]() { return "ok, state=" + DescribePeripheralStateForLog(session.peripheral); });
    return OMNIBLE_STATUS_OK;
}

OmniBleStatus ValidateProtocolConfigured(Session& session) {
    if (!session.protocol_configured) {
        SetError(session, "Protocol channel is not configured. Call omnible_protocol_configure_channel() first.");
        return OMNIBLE_STATUS_NOT_CONFIGURED;
    }
    return OMNIBLE_STATUS_OK;
}

omnible::ble::Bytes MakeByteArray(const uint8_t* data, size_t size) {
    if (size == 0) {
        return omnible::ble::Bytes();
    }
    return omnible::ble::Bytes(data, data + size);
}

bool CopyBufferToOutput(Session& session, const void* source, size_t source_size, uint8_t** data, size_t* data_size,
                        const char* failure_message) {
    if (data == nullptr || data_size == nullptr) {
        return false;
    }

    *data = nullptr;
    *data_size = source_size;
    if (source_size == 0) {
        return true;
    }

    *data = static_cast<uint8_t*>(std::malloc(source_size));
    if (*data == nullptr) {
        SetError(session, failure_message);
        *data_size = 0;
        return false;
    }

    std::memcpy(*data, source, source_size);
    return true;
}

std::string DescribePeripheralStateForLog(ApiPeripheral& peripheral) {
    std::ostringstream stream;
    stream << "initialized=" << (peripheral.initialized() ? 1 : 0);
    if (!peripheral.initialized()) {
        return stream.str();
    }

    try {
        stream << ", name=" << peripheral.identifier();
    } catch (const std::exception& ex) {
        stream << ", name=<error:" << ex.what() << ">";
    }

    try {
        stream << ", address=" << peripheral.address();
    } catch (const std::exception& ex) {
        stream << ", address=<error:" << ex.what() << ">";
    }

    try {
        stream << ", omnible_is_connected=" << (peripheral.is_connected() ? 1 : 0);
    } catch (const std::exception& ex) {
        stream << ", omnible_is_connected=<error:" << ex.what() << ">";
    }

    return stream.str();
}

bool ContainsServiceUuid(std::vector<omnible::ble::ServiceInfo>& services, const std::string* required_service_uuid) {
    if (required_service_uuid == nullptr || required_service_uuid->empty()) {
        return !services.empty();
    }

    const std::string normalized_required = NormalizeLower(*required_service_uuid);
    for (auto& service : services) {
        if (NormalizeLower(service.uuid) == normalized_required) {
            return true;
        }
    }

    return false;
}

bool IsPeripheralReadyWithRetry(ApiPeripheral& peripheral) {
    if (!peripheral.initialized()) {
        DiagnosticTrace("ready-check", "peripheral not initialized");
        return false;
    }

    if (peripheral.is_connected()) {
        DiagnosticLogLazy("ready-check",
                          [&]() { return "connected immediate, state=" + DescribePeripheralStateForLog(peripheral); });
        return true;
    }

    DiagnosticLogLazy("ready-check",
                      [&]() { return "not ready, state=" + DescribePeripheralStateForLog(peripheral); });
    return false;
}

bool IsPeripheralStableAfterConnect(ApiPeripheral& peripheral) {
#if defined(_WIN32)
    if (!peripheral.initialized()) {
        DiagnosticTrace("connect-stability", "peripheral not initialized");
        return false;
    }

    // Fast probe: a healthy peripheral answers is_connected() immediately, so the
    // first two checks reject a link that never came up with only one short delay.
    for (int attempt = 0; attempt < kWindowsConnectionStabilityFastChecks; ++attempt) {
        if (!peripheral.is_connected()) {
            DiagnosticLogLazy("connect-stability", [&]() {
                return "disconnected at check=" + std::to_string(attempt + 1) + ", state=" +
                       DescribePeripheralStateForLog(peripheral);
            });
            return false;
        }
        if (attempt + 1 < kWindowsConnectionStabilityFastChecks) {
            std::this_thread::sleep_for(std::chrono::milliseconds(kWindowsConnectionStabilityCheckDelayMs));
        }
    }
    // Fallback window: the fast probe drops a link that dies within a few
    // milliseconds; the remaining checks keep the original tolerance for devices
    // that drop a moment later, at the original 100 ms cadence.
    for (int attempt = kWindowsConnectionStabilityFastChecks; attempt < kWindowsConnectionStabilitySlowChecks; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(kWindowsConnectionStabilitySlowDelayMs));
        if (!peripheral.is_connected()) {
            DiagnosticLogLazy("connect-stability", [&]() {
                return "disconnected at check=" + std::to_string(attempt + 1) + ", state=" +
                       DescribePeripheralStateForLog(peripheral);
            });
            return false;
        }
    }

    DiagnosticLogLazy("connect-stability",
                      [&]() { return "stable, state=" + DescribePeripheralStateForLog(peripheral); });
    return true;
#else
    return IsPeripheralReadyWithRetry(peripheral);
#endif
}

std::vector<omnible::ble::ServiceInfo> QueryServicesWithRetry(ApiPeripheral& peripheral,
                                                       const std::string* required_service_uuid) {
    (void)IsPeripheralReadyWithRetry(peripheral);
    auto services = peripheral.services();
    DiagnosticLogLazy("query-services", [&]() {
        return std::string("initial count=") + std::to_string(services.size()) + ", required_service=" +
               (required_service_uuid != nullptr ? *required_service_uuid : "<any>") + ", state=" +
               DescribePeripheralStateForLog(peripheral);
    });

    (void)required_service_uuid;

    DiagnosticLogLazy("query-services", [&]() {
        return std::string("finish count=") + std::to_string(services.size()) + ", state=" +
               DescribePeripheralStateForLog(peripheral);
    });
    return services;
}

// Session-level accessor used by the steady-state read/write/notify paths. The
// first call enumerates through the backend; every later call reuses the cached
// snapshot, which removes the repeated `initial`/`finish` service round trips
// that showed up as two ~250 ms MTA stalls per operation in the stress log.
//
// The native Linux backend is the exception: Connect() has already verified the
// fixed protocol characteristic, and AttChannel resolves every other handle
// lazily (then merges it into its disk-backed handle cache). Walking the whole
// GATT table here would therefore repeat work on each connect while adding
// nothing, so the warm-up is skipped and the cache stays empty on that path.
const std::vector<omnible::ble::ServiceInfo>& CachedSessionServices(Session& session,
                                                              const std::string* required_service_uuid) {
#if defined(__linux__) && !defined(__ANDROID__)
    (void)required_service_uuid;
    (void)session;
    static const std::vector<omnible::ble::ServiceInfo> kNoEagerEnumeration;
    return kNoEagerEnumeration;
#else
    if (!session.cached_services_valid) {
        session.cached_services = QueryServicesWithRetry(session.peripheral, required_service_uuid);
        session.cached_services_valid = true;
    }
    return session.cached_services;
#endif
}

void InvalidateSessionServices(Session& session) {
    session.cached_services.clear();
    session.cached_services_valid = false;
}

bool CopyTextToProtocolField(const std::string& text, uint8_t* destination, size_t destination_size) {
    if (destination == nullptr) {
        return false;
    }

    std::memset(destination, 0, destination_size);
    if (text.size() > destination_size) {
        return false;
    }

    if (!text.empty()) {
        std::memcpy(destination, text.data(), text.size());
    }
    return true;
}

std::string ParseProtocolTextField(const uint8_t* source, size_t source_size) {
    if (source == nullptr || source_size == 0) {
        return {};
    }

    size_t end = source_size;
    while (end > 0 && source[end - 1] == 0) {
        --end;
    }

    return std::string(reinterpret_cast<const char*>(source), reinterpret_cast<const char*>(source + end));
}

std::string DescribeProtocolPayload(const uint8_t* payload, size_t payload_size) {
    std::string description = std::to_string(payload_size) + " bytes";
    if (payload == nullptr || payload_size == 0) {
        return description;
    }

    description += ", hex=";
    description.reserve(description.size() + payload_size * 3);

    constexpr char kHexDigits[] = "0123456789ABCDEF";
    for (size_t index = 0; index < payload_size; ++index) {
        if (index != 0) {
            description.push_back(' ');
        }

        const uint8_t value = payload[index];
        description.push_back(kHexDigits[(value >> 4) & 0x0F]);
        description.push_back(kHexDigits[value & 0x0F]);
    }

    return description;
}

std::string DescribeProtocolCommandId(const uint8_t* payload, size_t payload_size) {
    if (payload == nullptr || payload_size < kProtocolCommandIdLength) {
        return "<missing>";
    }

    return std::string(reinterpret_cast<const char*>(payload), kProtocolCommandIdLength);
}

bool HasExpectedProtocolCommandId(const uint8_t* payload, size_t payload_size, const char* command_id) {
    return payload != nullptr && command_id != nullptr && payload_size >= kProtocolCommandIdLength &&
           std::memcmp(payload, command_id, kProtocolCommandIdLength) == 0;
}

std::string ProtocolTraceContext(Session& session) {
    std::string text = "batch_id=" + std::to_string(session.diagnostic_batch_id) +
                       " session_id=" + std::to_string(session.diagnostic_session_id) +
                       " request_id=" + std::to_string(session.diagnostic_request_id) +
                       " ip_query=" + std::to_string(session.diagnostic_ip_query);
    if (session.active_snapshot_device_index != kNoSnapshotDeviceIndex) {
        text += " device_index=" + std::to_string(session.active_snapshot_device_index);
    }
    if (session.peripheral.initialized()) {
        text += " name=" + ::OmniBle::Diagnostics::Quote(session.peripheral.identifier()) +
                " address=" + session.peripheral.address();
    }
    return text;
}

void TraceProtocolResponse(Session& session, const char* expected, const uint8_t* payload, size_t size) {
    DiagnosticLogLazy("protocol-response", [&]() {
        const std::string actual = DescribeProtocolCommandId(payload, size);
        const size_t expected_size = std::strcmp(expected, kWifiConfigCommandId) == 0
                                         ? kWifiConfigResponseLength : kRequestIpResponseLength;
        std::string text = ProtocolTraceContext(session) + " expected=" + expected +
                           " actual=" + ::OmniBle::Diagnostics::Quote(actual) +
                           " bytes=" + std::to_string(size) + " expected_bytes=" + std::to_string(expected_size) +
                           " command_match=" + std::to_string(actual == expected) +
                           " length_match=" + std::to_string(size == expected_size);
        const bool wifi_response = actual == kWifiConfigCommandId && size == kWifiConfigResponseLength;
        const bool ip_response = actual == kRequestIpCommandId && size == kRequestIpResponseLength;
        if ((wifi_response || ip_response) && payload[4] >= '0' && payload[4] <= (wifi_response ? '1' : '3')) {
            text += " device_result=" + std::to_string(payload[4] - '0') +
                    " device_text=" + ::OmniBle::Diagnostics::Quote(ParseProtocolTextField(payload + 5, size - 5)) +
                    " hex=" + ::OmniBle::Diagnostics::Hex(payload, size);
        } else {
            // An echoed A001 request could contain credentials. Never dump it.
            text += " payload=redacted";
        }
        return text;
    });
}

class ProtocolIoTrace {
public:
    ProtocolIoTrace(Session& session, const uint8_t* data, size_t size, int timeout_ms)
        : session_(session), data_(data), size_(size), started_(std::chrono::steady_clock::now()) {
        enabled_ = IsTraceLoggingEnabled() && data != nullptr && size >= 4 &&
                   (std::memcmp(data, kWifiConfigCommandId, 4) == 0 ||
                    std::memcmp(data, kRequestIpCommandId, 4) == 0);
        if (enabled_) {
            ++session_.diagnostic_request_id;
            context_ = ProtocolTraceContext(session_) + " command=" +
                       ::OmniBle::Diagnostics::Quote(DescribeProtocolCommandId(data, size));
            DiagnosticTrace("protocol-io", context_ + " stage=prepare timeout_ms=" + std::to_string(timeout_ms));
        }
    }

    void WriteStarted() {
        if (!enabled_) return;
        phase_ = "write";
        operation_started_ = std::chrono::steady_clock::now();
        if (std::memcmp(data_, kWifiConfigCommandId, 4) == 0) {
            DiagnosticTrace("wifi-request", context_ + " stage=write-begin " +
                                ::OmniBle::Diagnostics::DescribeWifiRequest(data_, size_));
        } else {
            DiagnosticTrace("protocol-io", context_ + " stage=write-begin bytes=" + std::to_string(size_));
        }
    }

    void WriteFinished() {
        if (!enabled_) return;
        write_ms_ = Elapsed(operation_started_);
        phase_ = "poll-read";
        DiagnosticTrace("protocol-io", context_ + " stage=write-complete elapsed_ms=" + std::to_string(write_ms_));
    }

    void ReadStarted() {
        if (!enabled_) return;
        ++read_attempts_;
        operation_started_ = std::chrono::steady_clock::now();
    }

    void Fallback(const char* operation, const char* error) {
        if (!enabled_) return;
        DiagnosticTrace("protocol-io", context_ + " stage=fallback operation=" + operation +
                            " error=" + ::OmniBle::Diagnostics::Quote(error));
    }

    OmniBleStatus Finish(OmniBleStatus status, size_t bytes) {
        if (enabled_) {
            DiagnosticTrace("protocol-io", context_ + " stage=complete last_phase=" + phase_ +
                                " status=" + std::to_string(status) + " response_bytes=" + std::to_string(bytes) +
                                " write_ms=" + std::to_string(write_ms_) +
                                " read_attempts=" + std::to_string(read_attempts_) +
                                " last_operation_ms=" + std::to_string(Elapsed(operation_started_)) +
                                " total_ms=" + std::to_string(Elapsed(started_)) +
                                " error=" + ::OmniBle::Diagnostics::Quote(session_.last_error));
        }
        return status;
    }

private:
    static uint64_t Elapsed(std::chrono::steady_clock::time_point since) {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                        std::chrono::steady_clock::now() - since).count());
    }
    Session& session_;
    const uint8_t* data_;
    size_t size_;
    bool enabled_ = false;
    std::string context_;
    std::string phase_ = "validate";
    std::chrono::steady_clock::time_point started_;
    std::chrono::steady_clock::time_point operation_started_ = std::chrono::steady_clock::now();
    uint64_t write_ms_ = 0;
    uint64_t read_attempts_ = 0;
};

bool IsValidUtf8(const uint8_t* text, size_t text_size) {
    if (text == nullptr && text_size != 0) {
        return false;
    }

    size_t offset = 0;
    while (offset < text_size) {
        const uint8_t first = text[offset];
        if (first <= 0x7Fu) {
            ++offset;
            continue;
        }

        if (first >= 0xC2u && first <= 0xDFu) {
            if (offset + 1 >= text_size || (text[offset + 1] & 0xC0u) != 0x80u) {
                return false;
            }
            offset += 2;
            continue;
        }

        if (first == 0xE0u) {
            if (offset + 2 >= text_size || text[offset + 1] < 0xA0u || text[offset + 1] > 0xBFu ||
                (text[offset + 2] & 0xC0u) != 0x80u) {
                return false;
            }
            offset += 3;
            continue;
        }
        if ((first >= 0xE1u && first <= 0xECu) || (first >= 0xEEu && first <= 0xEFu)) {
            if (offset + 2 >= text_size || (text[offset + 1] & 0xC0u) != 0x80u ||
                (text[offset + 2] & 0xC0u) != 0x80u) {
                return false;
            }
            offset += 3;
            continue;
        }
        if (first == 0xEDu) {
            if (offset + 2 >= text_size || text[offset + 1] < 0x80u || text[offset + 1] > 0x9Fu ||
                (text[offset + 2] & 0xC0u) != 0x80u) {
                return false;
            }
            offset += 3;
            continue;
        }

        if (first == 0xF0u) {
            if (offset + 3 >= text_size || text[offset + 1] < 0x90u || text[offset + 1] > 0xBFu ||
                (text[offset + 2] & 0xC0u) != 0x80u || (text[offset + 3] & 0xC0u) != 0x80u) {
                return false;
            }
            offset += 4;
            continue;
        }
        if (first >= 0xF1u && first <= 0xF3u) {
            if (offset + 3 >= text_size || (text[offset + 1] & 0xC0u) != 0x80u ||
                (text[offset + 2] & 0xC0u) != 0x80u || (text[offset + 3] & 0xC0u) != 0x80u) {
                return false;
            }
            offset += 4;
            continue;
        }
        if (first == 0xF4u) {
            if (offset + 3 >= text_size || text[offset + 1] < 0x80u || text[offset + 1] > 0x8Fu ||
                (text[offset + 2] & 0xC0u) != 0x80u || (text[offset + 3] & 0xC0u) != 0x80u) {
                return false;
            }
            offset += 4;
            continue;
        }

        return false;
    }

    return true;
}

OmniBleStatus ParseWifiScanResponse(Session& session, const std::vector<std::vector<uint8_t>>& frames,
                                      OmniBleWifiScanResult** results, size_t* result_count,
                                      uint8_t* device_status_code) {
    if (frames.empty() || results == nullptr || result_count == nullptr) {
        SetError(session, "The Wi-Fi scan notify response is missing.");
        return OMNIBLE_STATUS_PROTOCOL_ERROR;
    }

    const uint8_t* first_response = frames.front().data();
    const size_t first_size = frames.front().size();
    if (first_size < kWifiScanFrameHeaderLength || first_size > kWifiScanFrameMaxLength ||
        !HasExpectedProtocolCommandId(first_response, first_size, kWifiScanCommandId)) {
        SetError(session, "The Wi-Fi scan notify response has an invalid command ID or frame length.");
        return OMNIBLE_STATUS_PROTOCOL_ERROR;
    }

    const uint8_t status_code = first_response[4];
    if (device_status_code != nullptr) {
        *device_status_code = status_code;
    }

    const uint16_t fragment_count = static_cast<uint16_t>(first_response[7]) |
                                    (static_cast<uint16_t>(first_response[8]) << 8u);
    const uint16_t total_ssid_count = static_cast<uint16_t>(first_response[9]) |
                                      (static_cast<uint16_t>(first_response[10]) << 8u);
    const uint16_t total_payload_length = static_cast<uint16_t>(first_response[11]) |
                                          (static_cast<uint16_t>(first_response[12]) << 8u);
    if (fragment_count == 0 || fragment_count != frames.size() || total_ssid_count > 255 ||
        total_payload_length > kWifiScanTotalPayloadMaxLength) {
        SetError(session, "The Wi-Fi scan notify response has an invalid or incomplete fragment count.");
        return OMNIBLE_STATUS_PROTOCOL_ERROR;
    }

    std::vector<uint8_t> payload;
    payload.reserve(total_payload_length);
    for (size_t frame_number = 0; frame_number < frames.size(); ++frame_number) {
        const auto& frame = frames[frame_number];
        if (frame.size() < kWifiScanFrameHeaderLength || frame.size() > kWifiScanFrameMaxLength ||
            !HasExpectedProtocolCommandId(frame.data(), frame.size(), kWifiScanCommandId)) {
            SetError(session, "The Wi-Fi scan notify response contains an invalid fragment.");
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }

        const uint16_t fragment_index = static_cast<uint16_t>(frame[5]) |
                                        (static_cast<uint16_t>(frame[6]) << 8u);
        const uint16_t current_fragment_count = static_cast<uint16_t>(frame[7]) |
                                                (static_cast<uint16_t>(frame[8]) << 8u);
        const uint16_t current_ssid_count = static_cast<uint16_t>(frame[9]) |
                                            (static_cast<uint16_t>(frame[10]) << 8u);
        const uint16_t current_total_length = static_cast<uint16_t>(frame[11]) |
                                              (static_cast<uint16_t>(frame[12]) << 8u);
        const uint16_t payload_length = static_cast<uint16_t>(frame[13]) |
                                        (static_cast<uint16_t>(frame[14]) << 8u);
        if (frame[4] != status_code || fragment_index != frame_number || current_fragment_count != fragment_count ||
            current_ssid_count != total_ssid_count || current_total_length != total_payload_length ||
            frame.size() != kWifiScanFrameHeaderLength + payload_length ||
            (status_code == 0 && payload_length == 0 && total_payload_length != 0) ||
            (status_code != 0 && (fragment_count != 1 || fragment_index != 0 || current_ssid_count != 0 ||
                                  current_total_length != 0 || payload_length != 0))) {
            SetError(session, "The Wi-Fi scan notify response contains inconsistent fragment fields.");
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }
        payload.insert(payload.end(), frame.begin() + kWifiScanFrameHeaderLength, frame.end());
    }

    if (status_code != 0) {
        SetError(session, "Wi-Fi scan failed on the device. Status code: " +
                              std::to_string(static_cast<unsigned int>(status_code)) + '.');
        return OMNIBLE_STATUS_REMOTE_ERROR;
    }

    std::vector<OmniBleWifiScanResult> parsed_results;
    parsed_results.reserve(total_ssid_count);
    size_t offset = 0;
    for (uint16_t index = 0; index < total_ssid_count; ++index) {
        if (offset >= payload.size()) {
            SetError(session, "The Wi-Fi scan notify response ends before an SSID length field.");
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }

        const uint8_t ssid_length = payload[offset++];
        if (ssid_length == 0 || ssid_length > OMNIBLE_A003_MAX_SSID_LENGTH ||
            ssid_length > payload.size() - offset) {
            SetError(session, "The Wi-Fi scan notify response contains an invalid SSID length.");
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }
        if (std::memchr(payload.data() + offset, 0, ssid_length) != nullptr ||
            !IsValidUtf8(payload.data() + offset, ssid_length)) {
            SetError(session, "The Wi-Fi scan notify response contains an SSID that is not valid UTF-8 text.");
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }

        OmniBleWifiScanResult result{};
        std::memcpy(result.ssid, payload.data() + offset, ssid_length);
        parsed_results.push_back(result);
        offset += ssid_length;
    }
    if (offset != payload.size() || payload.size() != total_payload_length) {
        SetError(session, "The Wi-Fi scan notify response contains trailing bytes after the SSID entries.");
        return OMNIBLE_STATUS_PROTOCOL_ERROR;
    }

    if (!parsed_results.empty()) {
        auto* allocated_results = static_cast<OmniBleWifiScanResult*>(
            std::calloc(parsed_results.size(), sizeof(OmniBleWifiScanResult)));
        if (allocated_results == nullptr) {
            SetError(session, "Memory allocation failed while returning Wi-Fi scan results.");
            return OMNIBLE_STATUS_OPERATION_FAILED;
        }
        std::memcpy(allocated_results, parsed_results.data(), parsed_results.size() * sizeof(OmniBleWifiScanResult));
        *results = allocated_results;
    }
    *result_count = parsed_results.size();
    ClearError(session);
    return OMNIBLE_STATUS_OK;
}

std::vector<uint8_t> BuildA004WristBluetoothSyncPayload(const char* const* device_names, size_t device_count,
                                                        std::string* error_message) {
    if (error_message != nullptr) {
        error_message->clear();
    }

    if (device_count == 0 || device_count > OMNIBLE_A004_MAX_DEVICE_COUNT) {
        if (error_message != nullptr) {
            *error_message = "Wrist Bluetooth sync requires 1 to " + std::to_string(OMNIBLE_A004_MAX_DEVICE_COUNT) +
                             " device names.";
        }
        return {};
    }

    if (device_names == nullptr) {
        if (error_message != nullptr) {
            *error_message = "Device names must not be null when device_count is non-zero.";
        }
        return {};
    }

    std::vector<std::string> names;
    names.reserve(device_count);

    size_t total_length = 1;  // Device Count field at offset 7.
    for (size_t index = 0; index < device_count; ++index) {
        const char* raw_name = device_names[index];
        if (raw_name == nullptr) {
            if (error_message != nullptr) {
                *error_message = "Device name at index " + std::to_string(index) + " must not be null.";
            }
            return {};
        }

        std::string name(raw_name);
        if (name.empty()) {
            if (error_message != nullptr) {
                *error_message = "Device name at index " + std::to_string(index) + " must not be empty.";
            }
            return {};
        }

        if (name.size() > OMNIBLE_A004_DEVICE_NAME_MAX_LENGTH) {
            if (error_message != nullptr) {
                *error_message = "Device name at index " + std::to_string(index) + " exceeds " +
                                 std::to_string(OMNIBLE_A004_DEVICE_NAME_MAX_LENGTH) + " bytes.";
            }
            return {};
        }

        total_length += 1 + name.size();
        names.push_back(std::move(name));
    }

    if (total_length > std::numeric_limits<uint16_t>::max()) {
        if (error_message != nullptr) {
            *error_message = "Sync payload is too large to encode.";
        }
        return {};
    }

    std::vector<uint8_t> request(7 + total_length, 0);
    std::memcpy(request.data(), kA004CommandId, kProtocolCommandIdLength);
    request[4] = kA004WristBluetoothSyncType;
    request[5] = static_cast<uint8_t>(total_length & 0xFFu);
    request[6] = static_cast<uint8_t>((total_length >> 8) & 0xFFu);
    request[7] = static_cast<uint8_t>(device_count);

    size_t offset = 8;
    for (const std::string& name : names) {
        request[offset++] = static_cast<uint8_t>(name.size());
        std::memcpy(request.data() + offset, name.data(), name.size());
        offset += name.size();
    }

    return request;
}

void ClearWifiConfigResponse(OmniBleWifiConfigResponse* response) {
    if (response == nullptr) {
        return;
    }

    response->result = 0;
    std::memset(response->reason, 0, sizeof(response->reason));
}

void ClearIpResponse(OmniBleIpResponse* response) {
    if (response == nullptr) {
        return;
    }

    response->result = 0;
    std::memset(response->ip, 0, sizeof(response->ip));
    std::memset(response->reason, 0, sizeof(response->reason));
}

void ClearProtocolResponseInfo(OmniBleProtocolResponseInfo* response_info) {
    if (response_info == nullptr) {
        return;
    }

    response_info->opcode = 0;
    response_info->request_id = 0;
    response_info->device_error_code = 0;
}

OmniBleStatus WriteRequestUnlocked(Session& session, const std::string& service,
                                   const std::string& characteristic, const uint8_t* data, size_t data_size);
OmniBleStatus ReadCharacteristicUnlocked(Session& session, const std::string& service,
                                         const std::string& characteristic, uint8_t** data, size_t* data_size);
std::string FormatRemoteError(uint16_t opcode, uint16_t request_id, uint16_t error_code);
OmniBleStatus WritePropertyAndReadResponse(Session& session, const uint8_t* data, size_t data_size,
                                           std::vector<uint8_t>* response);

uint16_t AllocateProtocolRequestId(Session& session) {
    uint16_t request_id = session.next_request_id;
    if (request_id == 0) {
        request_id = 1;
    }

    ++session.next_request_id;
    if (session.next_request_id == 0) {
        session.next_request_id = 1;
    }

    return request_id;
}

OmniBleStatus ExecuteProperty(Session& session, uint16_t opcode, uint32_t property_id,
                              const uint8_t* payload, size_t payload_size,
                              uint8_t** response_payload, size_t* response_payload_size,
                              OmniBleProtocolResponseInfo* response_info) {
    if(response_payload == nullptr || response_payload_size == nullptr) return OMNIBLE_STATUS_INVALID_ARGUMENT;
    *response_payload = nullptr;
    *response_payload_size = 0;
    ClearProtocolResponseInfo(response_info);

    OmniBleStatus status = ValidateConnected(session);
    if(status != OMNIBLE_STATUS_OK) return status;

    std::vector<uint8_t> response;
    OmniBleProtocolResponseInfo local_info{};
    std::string error;
    auto port = std::make_shared<libobsensor::omnible_property::OmniBleVendorDataPort>(
        [&session](const uint8_t *data, size_t size, std::vector<uint8_t> *response_data) {
            return WritePropertyAndReadResponse(session, data, size, response_data);
        });
    libobsensor::omnible_property::OmniBlePropertyExecutor executor(port, &session.next_property_request_id);
    status = executor.execute(opcode, property_id, payload, payload_size, &response,
                              &local_info, &error);
    DiagnosticLogLazy("property", [&]() {
        std::string message = "opcode=" + std::to_string(opcode) + ", property=" + std::to_string(property_id) +
                              ", request_id=" + std::to_string(local_info.request_id) + ", status=" +
                              std::to_string(static_cast<int>(status)) + ", device_error_code=" +
                              std::to_string(local_info.device_error_code) + ", response_bytes=" +
                              std::to_string(response.size());
        if(!error.empty()) message += ", error=" + error;
        return message;
    });
    if(response_info != nullptr) *response_info = local_info;
    if(status == OMNIBLE_STATUS_REMOTE_ERROR && local_info.device_error_code != 0) {
        SetError(session, FormatRemoteError(local_info.opcode, local_info.request_id, local_info.device_error_code));
    } else if(status != OMNIBLE_STATUS_OK && !error.empty()) {
        SetError(session, error);
    }
    if(status != OMNIBLE_STATUS_OK) return status;
    if(!CopyBufferToOutput(session, response.data(), response.size(), response_payload, response_payload_size,
                           "Memory allocation failed while returning property data.")) {
        return OMNIBLE_STATUS_OPERATION_FAILED;
    }
    ClearError(session);
    return OMNIBLE_STATUS_OK;
}

uint16_t QueryCurrentMtu(Session& session) {

    uint16_t mtu = session.peripheral.mtu();
    return mtu;
}

OmniBleStatus WriteCharacteristic(Session& session, const std::string& service, const std::string& characteristic,
                                    const uint8_t* data, size_t data_size, bool with_response) {
    OmniBleStatus status = ValidateConnected(session);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    if (service.empty() || characteristic.empty()) {
        SetError(session, "The service UUID and characteristic UUID must not be empty.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }


    (void)CachedSessionServices(session, &service);

    if (with_response) {
        session.peripheral.write_request(service, characteristic, MakeByteArray(data, data_size));
    } else {
        session.peripheral.write_command(service, characteristic, MakeByteArray(data, data_size));
    }

    ClearError(session);
    return OMNIBLE_STATUS_OK;
}

void FillProtocolResponseInfo(const OmniBle::Protocol::DecodedResponse& decoded,
                              OmniBleProtocolResponseInfo* response_info) {
    if (response_info == nullptr) {
        return;
    }

    response_info->opcode = decoded.opcode;
    response_info->request_id = decoded.request_id;
    response_info->device_error_code = decoded.error_code;
}

std::vector<uint8_t> BuildProtocolWifiConfigPayload(const char* ssid, const char* password,
                                                    std::string* error_message) {
    const std::string ssid_text = ssid != nullptr ? std::string(ssid) : std::string();
    const std::string password_text = password != nullptr ? std::string(password) : std::string();

    if (ssid_text.empty()) {
        if (error_message != nullptr) {
            *error_message = "Wi-Fi SSID must not be empty.";
        }
        return {};
    }
    if (ssid_text.size() > 255) {
        if (error_message != nullptr) {
            *error_message = "Wi-Fi SSID length must be in the range 1..255 bytes.";
        }
        return {};
    }
    if (password_text.size() > 255) {
        if (error_message != nullptr) {
            *error_message = "Wi-Fi password length must not exceed 255 bytes.";
        }
        return {};
    }

    std::vector<uint8_t> payload;
    payload.reserve(2 + ssid_text.size() + password_text.size());
    payload.push_back(static_cast<uint8_t>(ssid_text.size()));
    payload.insert(payload.end(), ssid_text.begin(), ssid_text.end());
    payload.push_back(static_cast<uint8_t>(password_text.size()));
    payload.insert(payload.end(), password_text.begin(), password_text.end());
    return payload;
}

std::string FormatRemoteError(uint16_t opcode, uint16_t request_id, uint16_t error_code) {
    std::ostringstream stream;
    stream << "Protocol command 0x" << std::hex << opcode << " requestId=" << std::dec << request_id
           << " failed with device error 0x" << std::hex << error_code << ".";
    return stream.str();
}

OmniBleStatus WriteRequestUnlocked(Session& session, const std::string& service, const std::string& characteristic,
                                     const uint8_t* data, size_t data_size) {
    try {
        (void)CachedSessionServices(session, &service);
        session.peripheral.write_request(service, characteristic, MakeByteArray(data, data_size));
        ClearError(session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        return MapException(session, ex);
    }
}

OmniBleStatus ReadCharacteristicUnlocked(Session& session, const std::string& service,
                                           const std::string& characteristic, uint8_t** data, size_t* data_size) {
    if (data == nullptr || data_size == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *data = nullptr;
    *data_size = 0;

    try {
        (void)CachedSessionServices(session, &service);
        const omnible::ble::Bytes payload = session.peripheral.read(service, characteristic);
        if (!CopyBufferToOutput(session, payload.data(), payload.size(), data, data_size,
                                "Memory allocation failed while returning BLE read data.")) {
            return OMNIBLE_STATUS_OPERATION_FAILED;
        }

        ClearError(session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        return MapException(session, ex);
    }
}

OmniBleStatus WaitForNotificationImpl(Session& session, const char* notify_service_uuid,
                                        const char* notify_characteristic_uuid, int timeout_ms, uint8_t** notify_data,
                                        size_t* notify_data_size) {
    if (notify_service_uuid == nullptr || notify_characteristic_uuid == nullptr || notify_data == nullptr ||
        notify_data_size == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *notify_data = nullptr;
    *notify_data_size = 0;

    OmniBleStatus status = ValidateConnected(session);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    const std::string notify_service = TrimCopy(notify_service_uuid);
    const std::string notify_characteristic = TrimCopy(notify_characteristic_uuid);
    if (notify_service.empty() || notify_characteristic.empty()) {
        SetError(session, "The notification service UUID and characteristic UUID must not be empty.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }


    (void)CachedSessionServices(session, &notify_service);
    const int effective_timeout = timeout_ms > 0 ? timeout_ms : kDefaultNotificationTimeoutMs;


    auto wait_state = std::make_shared<NotificationWaitState>();
    const auto callback = [wait_state](omnible::ble::Bytes payload) {
        std::lock_guard<std::mutex> guard(wait_state->mutex);
        if (wait_state->received) {
            return;
        }

        if (payload.empty()) {
            wait_state->payload.clear();
        } else {
            const auto* raw = reinterpret_cast<const uint8_t*>(payload.data());
            wait_state->payload.assign(raw, raw + payload.size());
        }
        wait_state->received = true;
        wait_state->cv.notify_all();
    };

    bool subscribed = false;
    try {
        try {
            session.peripheral.notify(notify_service, notify_characteristic, callback);
        } catch (const omnible::ble::BleError& error) {
            if (error.code() != omnible::ble::ErrorCode::NotSupported) throw;
            try {
                session.peripheral.indicate(notify_service, notify_characteristic, callback);
            } catch (const omnible::ble::BleError& error) {
                if (error.code() != omnible::ble::ErrorCode::NotSupported) throw;
                SetError(session,
                         "The notification characteristic does not support notifications or indications.");
                return OMNIBLE_STATUS_OPERATION_FAILED;
            }
        }
        subscribed = true;

        std::unique_lock<std::mutex> state_guard(wait_state->mutex);
        const bool received = wait_state->cv.wait_for(
            state_guard, std::chrono::milliseconds(effective_timeout), [wait_state]() { return wait_state->received; });
        state_guard.unlock();

        try {
            session.peripheral.unsubscribe(notify_service, notify_characteristic);
            subscribed = false;
        } catch (const std::exception& ex) {
            subscribed = false;
            return MapExceptionWithContext(session, ex, "Received the notification, but failed to unsubscribe: ");
        }

        if (!received) {
            SetError(session, "Timed out waiting for a BLE notification or indication.");
            return OMNIBLE_STATUS_OPERATION_FAILED;
        }

        if (!CopyBufferToOutput(session, wait_state->payload.data(), wait_state->payload.size(), notify_data,
                                notify_data_size, "Memory allocation failed while returning BLE notification data.")) {
            return OMNIBLE_STATUS_OPERATION_FAILED;
        }

        ClearError(session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        if (subscribed) {
            try {
                session.peripheral.unsubscribe(notify_service, notify_characteristic);
            } catch (...) {
            }
        }
        if (*notify_data != nullptr) {
            std::free(*notify_data);
            *notify_data = nullptr;
        }
        *notify_data_size = 0;
        return MapExceptionWithContext(session, ex, "Failed while subscribing for notification/indication: ");
    }
}

template <typename WriteOperation>
OmniBleStatus WriteAndWaitForNotificationImpl(Session& session, const char* write_service_uuid,
                                                const char* write_characteristic_uuid, const uint8_t* write_data,
                                                size_t write_data_size, const char* notify_service_uuid,
                                                const char* notify_characteristic_uuid, int timeout_ms,
                                                uint8_t** notify_data, size_t* notify_data_size,
                                                bool write_with_response, WriteOperation&& write_operation) {
    if (write_service_uuid == nullptr || write_characteristic_uuid == nullptr || notify_service_uuid == nullptr ||
        notify_characteristic_uuid == nullptr || notify_data == nullptr || notify_data_size == nullptr ||
        (write_data == nullptr && write_data_size != 0)) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *notify_data = nullptr;
    *notify_data_size = 0;

    OmniBleStatus status = ValidateConnected(session);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    const std::string write_service = TrimCopy(write_service_uuid);
    const std::string write_characteristic = TrimCopy(write_characteristic_uuid);
    const std::string notify_service = TrimCopy(notify_service_uuid);
    const std::string notify_characteristic = TrimCopy(notify_characteristic_uuid);
    if (write_service.empty() || write_characteristic.empty() || notify_service.empty() || notify_characteristic.empty()) {
        SetError(session, "The service UUID and characteristic UUID values must not be empty.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }


    // Only the Linux direct-ATT path distinguishes a write request from a write
    // command by this parameter; every other backend receives the distinction
    // through write_operation. Mark it used so the unused parameter does not
    // trip -Wunused-parameter (C4100) on the platforms that do not read it.
    (void)write_with_response;

    (void)CachedSessionServices(session, &write_service);
    (void)CachedSessionServices(session, &notify_service);

    const int effective_timeout = timeout_ms > 0 ? timeout_ms : kDefaultNotificationTimeoutMs;

    auto wait_state = std::make_shared<NotificationWaitState>();
    const auto callback = [wait_state](omnible::ble::Bytes payload) {
        std::lock_guard<std::mutex> guard(wait_state->mutex);
        if (wait_state->received) {
            return;
        }

        if (payload.empty()) {
            wait_state->payload.clear();
        } else {
            const auto* raw = reinterpret_cast<const uint8_t*>(payload.data());
            wait_state->payload.assign(raw, raw + payload.size());
        }
        wait_state->received = true;
        wait_state->cv.notify_all();
    };

    bool subscribed = false;
    try {
        try {
            session.peripheral.notify(notify_service, notify_characteristic, callback);
        } catch (const omnible::ble::BleError& error) {
            if (error.code() != omnible::ble::ErrorCode::NotSupported) throw;
            try {
                session.peripheral.indicate(notify_service, notify_characteristic, callback);
            } catch (const omnible::ble::BleError& error) {
                if (error.code() != omnible::ble::ErrorCode::NotSupported) throw;
                SetError(session,
                         "The notification characteristic does not support notifications or indications.");
                return OMNIBLE_STATUS_OPERATION_FAILED;
            }
        }
        subscribed = true;

        try {
            write_operation(write_service, write_characteristic);
        } catch (const std::exception& ex) {
            try {
                session.peripheral.unsubscribe(notify_service, notify_characteristic);
            } catch (...) {
            }
            subscribed = false;
            return MapExceptionWithContext(session, ex, "Failed while writing after notification subscription: ");
        }

        std::unique_lock<std::mutex> state_guard(wait_state->mutex);
        const bool received = wait_state->cv.wait_for(
            state_guard, std::chrono::milliseconds(effective_timeout), [wait_state]() { return wait_state->received; });
        state_guard.unlock();

        try {
            session.peripheral.unsubscribe(notify_service, notify_characteristic);
            subscribed = false;
        } catch (const std::exception& ex) {
            subscribed = false;
            return MapExceptionWithContext(session, ex, "Received the notification, but failed to unsubscribe: ");
        }

        if (!received) {
            SetError(session, "Timed out waiting for a BLE notification or indication after the write operation.");
            return OMNIBLE_STATUS_OPERATION_FAILED;
        }

        if (!CopyBufferToOutput(session, wait_state->payload.data(), wait_state->payload.size(), notify_data,
                                notify_data_size, "Memory allocation failed while returning BLE notification data.")) {
            return OMNIBLE_STATUS_OPERATION_FAILED;
        }

        ClearError(session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        if (subscribed) {
            try {
                session.peripheral.unsubscribe(notify_service, notify_characteristic);
            } catch (...) {
            }
        }
        if (*notify_data != nullptr) {
            std::free(*notify_data);
            *notify_data = nullptr;
        }
        *notify_data_size = 0;
        return MapExceptionWithContext(session, ex, "Failed while subscribing for notification/indication: ");
    }
}

OmniBleStatus WritePropertyAndReadResponse(Session& session, const uint8_t* data, size_t data_size,
                                           std::vector<uint8_t>* response) {
    if(response == nullptr) return OMNIBLE_STATUS_INVALID_ARGUMENT;
    response->clear();

    // The Property response characteristic is read-only. The firmware applies
    // the request before returning the completed response through GATT Read;
    // no notification subscription or CCCD write is needed for this channel.
    OmniBleStatus status = WriteRequestUnlocked(
        session, kPropertyServiceUuid, kPropertyRequestCharacteristicUuid, data, data_size);
    DiagnosticLogLazy("property-write", [&]() {
        return "request_bytes=" + std::to_string(data_size) + ", status=" +
               std::to_string(static_cast<int>(status));
    });
    if(status != OMNIBLE_STATUS_OK) return status;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kPropertyReadTimeoutMs);
    // Propagate the same absolute deadline to the platform BLE backend. This
    // prevents one individual Read call from blocking beyond the 15-second
    // Property Channel response budget.
    ApiOperationBudget budget(deadline);
    for(;;) {
        uint8_t* raw = nullptr;
        size_t raw_size = 0;
        status = ReadCharacteristicUnlocked(session, kPropertyServiceUuid,
                                             kPropertyResponseCharacteristicUuid, &raw, &raw_size);
        if(status == OMNIBLE_STATUS_OK && raw != nullptr && raw_size != 0) {
            response->assign(raw, raw + raw_size);
            std::free(raw);
            DiagnosticLogLazy("property-read", [&]() {
                return "response_bytes=" + std::to_string(raw_size) + ", status=0";
            });
            return OMNIBLE_STATUS_OK;
        }
        std::free(raw);

        if(status != OMNIBLE_STATUS_OK && status != OMNIBLE_STATUS_TIMEOUT) {
            DiagnosticLogLazy("property-read", [&]() {
                return "response_bytes=0, status=" + std::to_string(static_cast<int>(status)) +
                       ", error=read failed";
            });
            return status;
        }
        if(std::chrono::steady_clock::now() >= deadline) {
            DiagnosticLogLazy("property-read", [&]() {
                return "response_bytes=0, status=" + std::to_string(static_cast<int>(OMNIBLE_STATUS_TIMEOUT)) +
                       ", error=response timeout";
            });
            return OMNIBLE_STATUS_TIMEOUT;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(kPropertyReadRetryIntervalMs));
    }
}

template <typename WriteOperation>
OmniBleStatus WriteAndCollectWifiNotificationsImpl(
    Session& session, const char* write_service_uuid, const char* write_characteristic_uuid,
    const uint8_t* write_data, size_t write_data_size, const char* notify_service_uuid,
    const char* notify_characteristic_uuid, int timeout_ms, std::vector<std::vector<uint8_t>>* frames,
    WriteOperation&& write_operation) {
    if (frames == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    if (write_data == nullptr && write_data_size != 0) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    frames->clear();
    OmniBleStatus status = ValidateConnected(session);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    const std::string write_service = TrimCopy(write_service_uuid);
    const std::string write_characteristic = TrimCopy(write_characteristic_uuid);
    const std::string notify_service = TrimCopy(notify_service_uuid);
    const std::string notify_characteristic = TrimCopy(notify_characteristic_uuid);
    if (write_service.empty() || write_characteristic.empty() || notify_service.empty() || notify_characteristic.empty()) {
        SetError(session, "The service UUID and characteristic UUID values must not be empty.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }


    (void)CachedSessionServices(session, &write_service);
    (void)CachedSessionServices(session, &notify_service);
    const int first_timeout = timeout_ms > 0 ? timeout_ms : kDefaultWifiScanTimeoutMs;
    auto wait_state = std::make_shared<NotificationWaitState>();
    const auto callback = [wait_state](omnible::ble::Bytes payload) {
        std::lock_guard<std::mutex> guard(wait_state->mutex);
        ++wait_state->notification_count;
        std::vector<uint8_t> frame;
        if (!payload.empty()) {
            const auto* raw = reinterpret_cast<const uint8_t*>(payload.data());
            frame.assign(raw, raw + payload.size());
        }
        DiagnosticLog("wifi-scan-notify", "Received notification #" +
                                         std::to_string(wait_state->notification_count) + ", length=" +
                                         std::to_string(frame.size()) + ": " +
                                         DescribeProtocolPayload(frame.data(), frame.size()));
        if (!wait_state->received) {
            wait_state->payload = std::move(frame);
            wait_state->received = true;
        } else {
            wait_state->extra_payloads.push_back(std::move(frame));
        }
        wait_state->cv.notify_all();
    };

    bool subscribed = false;
    try {
        try {
            session.peripheral.notify(notify_service, notify_characteristic, callback);
        } catch (const omnible::ble::BleError& error) {
            if (error.code() != omnible::ble::ErrorCode::NotSupported) throw;
            session.peripheral.indicate(notify_service, notify_characteristic, callback);
        }
        subscribed = true;
        try {
            write_operation(write_service, write_characteristic);
        } catch (const std::exception& ex) {
            session.peripheral.unsubscribe(notify_service, notify_characteristic);
            subscribed = false;
            return MapExceptionWithContext(session, ex, "Failed while writing after notification subscription: ");
        }

        std::unique_lock<std::mutex> state_guard(wait_state->mutex);
        if (!wait_state->cv.wait_for(state_guard, std::chrono::milliseconds(first_timeout),
                                     [wait_state]() { return wait_state->received; })) {
            state_guard.unlock();
            session.peripheral.unsubscribe(notify_service, notify_characteristic);
            subscribed = false;
            SetError(session, "Timed out waiting for the first Wi-Fi scan notification fragment.");
            return OMNIBLE_STATUS_OPERATION_FAILED;
        }

        size_t expected_count = 1;
        if (wait_state->payload.size() >= kWifiScanFrameHeaderLength) {
            expected_count = static_cast<size_t>(wait_state->payload[7]) |
                             (static_cast<size_t>(wait_state->payload[8]) << 8u);
        }
        while (expected_count > 1 && wait_state->extra_payloads.size() + 1 < expected_count) {
            if (!wait_state->cv.wait_for(state_guard, std::chrono::milliseconds(kWifiScanNextFragmentTimeoutMs),
                                         [wait_state, expected_count]() {
                                             return wait_state->extra_payloads.size() + 1 >= expected_count;
                                         })) {
                state_guard.unlock();
                session.peripheral.unsubscribe(notify_service, notify_characteristic);
                subscribed = false;
                SetError(session, "Timed out waiting for a Wi-Fi scan notification fragment.");
                return OMNIBLE_STATUS_OPERATION_FAILED;
            }
        }
        frames->push_back(wait_state->payload);
        frames->insert(frames->end(), wait_state->extra_payloads.begin(), wait_state->extra_payloads.end());
        state_guard.unlock();

        session.peripheral.unsubscribe(notify_service, notify_characteristic);
        subscribed = false;
        ClearError(session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        if (subscribed) {
            try {
                session.peripheral.unsubscribe(notify_service, notify_characteristic);
            } catch (...) {
            }
        }
        frames->clear();
        return MapExceptionWithContext(session, ex, "Failed while collecting Wi-Fi scan notifications: ");
    }
}

OmniBleStatus WriteRequestAndPollReadCore(Session& session, const char* write_service_uuid,
                                            const char* write_characteristic_uuid, const uint8_t* write_data,
                                            size_t write_data_size, const char* read_service_uuid,
                                            const char* read_characteristic_uuid, int timeout_ms, uint8_t** read_data,
                                            size_t* read_data_size, ProtocolIoTrace& trace) {
    if (write_service_uuid == nullptr || write_characteristic_uuid == nullptr || read_service_uuid == nullptr ||
        read_characteristic_uuid == nullptr || read_data == nullptr || read_data_size == nullptr ||
        (write_data == nullptr && write_data_size != 0)) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *read_data = nullptr;
    *read_data_size = 0;

    const int effective_timeout = timeout_ms > 0 ? timeout_ms : kDefaultPollReadTimeoutMs;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(effective_timeout);
#if defined(_WIN32)
    ApiOperationBudget budget(deadline);
#endif
    OmniBleStatus status = ValidateConnected(session);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    const std::string write_service = TrimCopy(write_service_uuid);
    const std::string write_characteristic = TrimCopy(write_characteristic_uuid);
    const std::string read_service = TrimCopy(read_service_uuid);
    const std::string read_characteristic = TrimCopy(read_characteristic_uuid);
    if (write_service.empty() || write_characteristic.empty() || read_service.empty() || read_characteristic.empty()) {
        SetError(session, "The service UUID and characteristic UUID values must not be empty.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }


    trace.WriteStarted();
    try {
        {
            session.peripheral.write_request(write_service, write_characteristic, MakeByteArray(write_data, write_data_size));
            ClearError(session);
        }
    } catch (const std::exception& ex) {
        return MapException(session, ex);
    }

    trace.WriteFinished();
    bool saw_empty_read = false;
    std::string last_read_error;

    while (std::chrono::steady_clock::now() < deadline) {
        trace.ReadStarted();
        try {
            {
                const omnible::ble::Bytes payload = session.peripheral.read(read_service, read_characteristic);
                if (std::chrono::steady_clock::now() >= deadline) break;
                if (!payload.empty()) {
                    if (!CopyBufferToOutput(session, payload.data(), payload.size(), read_data, read_data_size,
                                            "Memory allocation failed while returning BLE read data after the write "
                                            "operation.")) {
                        return OMNIBLE_STATUS_OPERATION_FAILED;
                    }

                    ClearError(session);
                    return OMNIBLE_STATUS_OK;
                }

                saw_empty_read = true;
                last_read_error.clear();
                ClearError(session);
            }
        } catch (const std::exception& ex) {
            status = MapException(session, ex);
            if (status == OMNIBLE_STATUS_INVALID_ARGUMENT || status == OMNIBLE_STATUS_NOT_CONNECTED ||
                status == OMNIBLE_STATUS_DEVICE_NOT_FOUND) {
                return status;
            }
            last_read_error = session.last_error;
        }

        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            break;
        }

        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
        const auto sleep_duration = std::min(std::chrono::milliseconds(kReadPollIntervalMs), remaining);
        if (sleep_duration.count() > 0) {
            std::this_thread::sleep_for(sleep_duration);
        }
    }

    if (saw_empty_read && last_read_error.empty()) {
        SetError(session, "Timed out waiting for a non-empty BLE read response after the write operation.");
    } else if (last_read_error.empty()) {
        SetError(session, "Timed out polling the BLE read response after the write operation.");
    } else {
        SetError(session,
                 std::string("Timed out polling the BLE read response after the write operation. Last error: ") +
                     last_read_error);
    }
    return OMNIBLE_STATUS_TIMEOUT;
}

OmniBleStatus WriteRequestAndPollReadImpl(Session& session, const char* write_service_uuid,
                                             const char* write_characteristic_uuid, const uint8_t* write_data,
                                             size_t write_data_size, const char* read_service_uuid,
                                             const char* read_characteristic_uuid, int timeout_ms, uint8_t** read_data,
                                             size_t* read_data_size) {
    ProtocolIoTrace trace(session, write_data, write_data_size,
                          timeout_ms > 0 ? timeout_ms : kDefaultPollReadTimeoutMs);
    try {
        const OmniBleStatus status = WriteRequestAndPollReadCore(session, write_service_uuid, write_characteristic_uuid,
                                                                  write_data, write_data_size, read_service_uuid,
                                                                  read_characteristic_uuid, timeout_ms, read_data,
                                                                  read_data_size, trace);
        return trace.Finish(status, status == OMNIBLE_STATUS_OK && read_data_size != nullptr ? *read_data_size : 0);
    } catch (...) {
        trace.Finish(OMNIBLE_STATUS_OPERATION_FAILED, 0);
        throw;
    }
}

std::vector<DiscoveredPeripheral> ScanPeripheralsInternal(Session& session, int scan_timeout_ms,
                                                          OmniBleScanResultCallback callback, void* user_data,
                                                          OmniBleStatus* out_status,
                                                          bool wait_for_scan_lock = true) {
    if (out_status == nullptr) {
        throw std::invalid_argument("out_status must not be null");
    }

    if (!IsRuntimeReady(session)) {
        *out_status = OMNIBLE_STATUS_OPERATION_FAILED;
        return {};
    }

#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_DEBUG, "OmniBle",
                        "ScanPeripheralsInternal enter timeoutMs=%d", scan_timeout_ms);
#endif

#if defined(_WIN32)
    std::unique_lock<omnible::ble::SharedMutex> scan_guard(g_windows_scan_connect_mutex, std::defer_lock);
    if (!wait_for_scan_lock) {
        if (!scan_guard.try_lock()) {
            *out_status = OMNIBLE_STATUS_OPERATION_FAILED;
            return {};
        }
    } else {
        const auto scan_budget = omnible::ble::OperationBudget::Current();
        if (scan_budget == omnible::ble::BudgetTimePoint::max()) scan_guard.lock();
        else if (!scan_guard.try_lock_until(scan_budget)) throw omnible::ble::BleError(omnible::ble::ErrorCode::Timeout,
            "BLE operation deadline expired while waiting for the Windows adapter scan lock.");
    }
    CheckApiOperationBudget();
#else
    (void)wait_for_scan_lock;
#endif

    if (!session.backend) session.backend = omnible::ble::CreateBackend();
    bool bluetooth_enabled = session.backend->BluetoothAvailable(omnible::vendor::CurrentOperationContext());
#if defined(__APPLE__)
    if (!bluetooth_enabled) {
        bluetooth_enabled = WaitForAppleBluetoothAuthorizationIfNeeded(*session.backend);
    }
#endif

    if (!bluetooth_enabled) {
        std::string unavailable_message = "Bluetooth is disabled or unavailable.";
#if defined(__APPLE__)
        unavailable_message = BuildAppleBluetoothUnavailableMessage();
#endif
        SetError(session, unavailable_message);
        *out_status = OMNIBLE_STATUS_BLUETOOTH_UNAVAILABLE;
        return {};
    }

    auto adapters = session.backend->Adapters(omnible::vendor::CurrentOperationContext());
#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_DEBUG, "OmniBle",
                        "ScanPeripheralsInternal bluetooth=%d adapters=%zu",
                        bluetooth_enabled ? 1 : 0, adapters.size());
#endif
    if (adapters.empty()) {
        SetError(session, "No BLE adapter was found on this host.");
        *out_status = OMNIBLE_STATUS_ADAPTER_NOT_FOUND;
        return {};
    }

    const int effective_timeout = scan_timeout_ms > 0 ? scan_timeout_ms : kDefaultScanTimeoutMs;
    const bool filter_unnamed = ShouldFilterUnnamedScanResults();

    std::vector<DiscoveredPeripheral> discovered;
    for (auto& adapter : adapters) {
        const auto context = omnible::vendor::CurrentOperationContext();
        try {
            adapter->StartScan([callback, user_data, filter_unnamed](omnible::ble::DeviceInfo device,
                               omnible::ble::PeripheralPtr, omnible::ble::ScanEvent event) {
                DispatchScanResultCallback(device, filter_unnamed, callback,
                    event == omnible::ble::ScanEvent::Found ? OMNIBLE_SCAN_EVENT_FOUND : OMNIBLE_SCAN_EVENT_UPDATED,
                    user_data);
            }, context);
            const auto scan_end = std::chrono::steady_clock::now() + std::chrono::milliseconds(effective_timeout);
            while (std::chrono::steady_clock::now() < scan_end) {
                context.Check();
                std::this_thread::sleep_until(std::min({scan_end, context.deadline,
                    std::chrono::steady_clock::now() + std::chrono::milliseconds(20)}));
            }
            adapter->StopScan();
            context.Check();
            for (auto& peripheral : adapter->ScanResults(context)) {
                discovered.push_back({ApiAdapter(adapter), ApiPeripheral(std::move(peripheral))});
            }
#if defined(__ANDROID__)
            __android_log_print(ANDROID_LOG_DEBUG, "OmniBle",
                                "ScanPeripheralsInternal adapter results=%zu", discovered.size());
#endif
        } catch (...) {
            // Startup and stop failures still revoke callbacks. Preserve the first error.
            try { adapter->StopScan(); } catch (...) {}
            throw;
        }
    }

    const size_t discovered_before_filter = discovered.size();
    if (filter_unnamed) {
        FilterUnnamedScanResults(&discovered);
        DiagnosticLogLazy("scan", [&]() {
            return "name-filtered scan results count=" + std::to_string(discovered.size()) +
                   ", raw_count=" + std::to_string(discovered_before_filter);
        });
    } else {
        DiagnosticLogLazy("scan", [&]() {
            return "unnamed-device scan filter disabled via OMNIBLE_ALLOW_UNNAMED_SCAN_RESULTS. count=" +
                   std::to_string(discovered.size());
        });
    }

    ClearError(session);
    *out_status = OMNIBLE_STATUS_OK;
    StoreRecentScanResults(session, discovered);
    return session.recent_scan_results;
}

std::vector<DiscoveredPeripheral> ScanPeripherals(Session& session, int scan_timeout_ms,
                                                  OmniBleStatus* out_status,
                                                  bool wait_for_scan_lock = true) {
    return ScanPeripheralsInternal(session, scan_timeout_ms, nullptr, nullptr, out_status, wait_for_scan_lock);
}

const std::vector<DiscoveredPeripheral>* TryGetRecentScanResults(Session& session) {
    if (!IsRecentScanReusable(session)) {
        return nullptr;
    }

    return &session.recent_scan_results;
}

std::vector<DiscoveredPeripheral> ScanPeripheralsWithReuse(Session& session, int scan_timeout_ms,
                                                           OmniBleStatus* out_status) {
    if (const auto* recent = TryGetRecentScanResults(session)) {
        ClearError(session);
        *out_status = OMNIBLE_STATUS_OK;
        DiagnosticLogLazy("scan", [&]() {
            return "reused recent scan results count=" + std::to_string(recent->size());
        });
        return *recent;
    }

    return ScanPeripherals(session, scan_timeout_ms, out_status);
}

std::vector<OmniBleDeviceInfo> BuildDeviceInfoList(std::vector<DiscoveredPeripheral>& discovered) {
    std::vector<OmniBleDeviceInfo> items;
    items.reserve(discovered.size());

    for (auto& entry : discovered) {
        OmniBleDeviceInfo item{};
        CopyPeripheralToDeviceInfo(entry.peripheral, &item);
        items.push_back(item);
    }

    return items;
}

template <typename Matcher>
OmniBleStatus ConnectImpl(Session& session, const char* key, int scan_timeout_ms, Matcher&& matcher,
                            const char* key_name) {
    const std::string target = TrimCopy(key);
    if (target.empty()) {
        SetError(session, std::string("The ") + key_name + " must not be empty.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    try {
        // Link state alone cannot prove that the previous object released GATT
        // resources. Cleanup also preserves snapshot leases if it fails.
        DisconnectUnlocked(session);
    } catch (const std::exception& ex) {
        return MapException(session, ex);
    }

    try {
        OmniBleStatus scan_status = OMNIBLE_STATUS_OK;
        auto discovered = ScanPeripheralsWithReuse(session, scan_timeout_ms, &scan_status);
        if (scan_status != OMNIBLE_STATUS_OK) {
            return scan_status;
        }

        bool found = false;
        int16_t best_rssi = std::numeric_limits<int16_t>::min();
        ApiAdapter best_adapter;
        ApiPeripheral best_peripheral;
        auto disconnect_pending = [](ApiPeripheral* peripheral) noexcept {
            try {
                ApiCleanupBudget cleanup_budget;
                peripheral->disconnect();
            } catch (...) {
                // Preserve the original connection error if cleanup also fails.
            }
        };
        // Keep the selected object alive for cleanup even if connect() throws.
        std::unique_ptr<ApiPeripheral, decltype(disconnect_pending)> pending_connection(
            nullptr, disconnect_pending);

        for (auto& entry : discovered) {
            auto& peripheral = entry.peripheral;

            if (!peripheral.is_connectable()) {
                continue;
            }

            if (!matcher(peripheral, target)) {
                continue;
            }

            const int16_t current_rssi = peripheral.rssi();
            if (!found || current_rssi > best_rssi) {
                best_rssi = current_rssi;
                best_adapter = entry.adapter;
                best_peripheral = peripheral;
                found = true;
            }
        }

        if (!found) {
            SetError(session, std::string("No BLE device matched the specified ") + key_name + ".");
            return OMNIBLE_STATUS_DEVICE_NOT_FOUND;
        }

        DiagnosticLogLazy("connect", [&]() {
            return std::string("selected device key=") + target + ", match_field=" + key_name +
                   ", state_before_connect=" + DescribePeripheralStateForLog(best_peripheral);
        });
#if defined(_WIN32)
        omnible::ble::ReaderLock connect_guard(g_windows_scan_connect_mutex, omnible::ble::OperationBudget::Current());
        if (!connect_guard.locked()) throw omnible::ble::BleError(omnible::ble::ErrorCode::Timeout,
            "BLE operation deadline expired while waiting for the Windows adapter connection lock.");
        CheckApiOperationBudget();
#endif
        pending_connection.reset(&best_peripheral);
        best_peripheral.connect();
        DiagnosticLogLazy("connect",
                          [&]() { return "connect-returned state=" + DescribePeripheralStateForLog(best_peripheral); });
        if (!IsPeripheralStableAfterConnect(best_peripheral)) {
            const std::string detail = DescribePeripheralStateForLog(best_peripheral);
            DiagnosticLogLazy("connect", [&]() { return "connection-not-stable state=" + detail; });
            SetError(session, "BLE peripheral disconnected during connection setup. State: " + detail);
            return OMNIBLE_STATUS_NOT_CONNECTED;
        }
        if (!IsPeripheralReadyWithRetry(best_peripheral)) {
            const std::string detail = DescribePeripheralStateForLog(best_peripheral);
            DiagnosticLogLazy("connect", [&]() { return "disconnected-after-service-query state=" + detail; });
            SetError(session, "BLE peripheral disconnected during service discovery. State: " + detail);
            return OMNIBLE_STATUS_NOT_CONNECTED;
        }
#if defined(_WIN32)
        DiagnosticTrace("connect", "Windows fast-path skipped eager characteristic enumeration after connect()");
#elif defined(__linux__) && !defined(__ANDROID__)
        // The native Linux backend connects over a direct LE ATT socket and, like
        // the reference implementation, already verified the fixed protocol
        // characteristic during connect(). Enumerating the whole GATT table here
        // would repeat that walk on every connect, so the eager query is skipped
        // and the handle table is discovered lazily or from the disk cache.
        DiagnosticTrace("connect",
                        "Linux direct-ATT fast-path skipped eager characteristic enumeration after connect()");
#else
        auto connected_services = QueryServicesWithRetry(best_peripheral);
        if (connected_services.empty()) {
            const std::string detail = DescribePeripheralStateForLog(best_peripheral);
            DiagnosticLogLazy("connect", [&]() { return "no-services-after-connect state=" + detail; });
            SetError(session, "BLE connection reported success but no GATT services were available. State: " + detail);
            return OMNIBLE_STATUS_NOT_CONNECTED;
        }
#endif
        DiagnosticLogLazy("connect", [&]() {
            return "post-connect-validation state=" + DescribePeripheralStateForLog(best_peripheral);
        });
        session.adapter = std::move(best_adapter);
        session.peripheral = best_peripheral;
        DiagnosticLogLazy("connect",
                          [&]() { return "session-updated state=" + DescribePeripheralStateForLog(session.peripheral); });
        ClearError(session);
        pending_connection.release();
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        ResetPeripheralUnlocked(session);
        return MapException(session, ex);
    }
}

std::vector<OmniBleCharacteristicInfo> CollectCharacteristics(ApiPeripheral& peripheral) {

    std::vector<OmniBleCharacteristicInfo> items;
    auto services = QueryServicesWithRetry(peripheral);
    for (auto& service : services) {
        for (auto& characteristic : service.characteristics) {
            OmniBleCharacteristicInfo item{};
            CopyStringToFixed(service.uuid, item.service_uuid);
            CopyStringToFixed(characteristic.id.characteristic_uuid, item.characteristic_uuid);
            item.can_read = characteristic.can_read ? 1 : 0;
            item.can_write_request = characteristic.can_write_request ? 1 : 0;
            item.can_write_command = characteristic.can_write_command ? 1 : 0;
            item.can_notify = characteristic.can_notify ? 1 : 0;
            item.can_indicate = characteristic.can_indicate ? 1 : 0;
            items.push_back(item);
        }
    }
    return items;
}

}  // namespace

extern "C" {

#if defined(__ANDROID__)
OmniBleStatus omnible_android_initialize_java_vm(void* java_vm) {
    if (java_vm == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    // Native Android: the self-developed bridge keeps its own JavaVM, minted
    // from the JNIEnv passed to RegisterAndroidBridge(). Storing the JVM here
    // keeps omnible_android_initialize_java_vm() meaningful before the wrapper's
    // context-based registration runs (JNI_OnLoad has no Context yet).
    JavaVM* vm = static_cast<JavaVM*>(java_vm);
    JNIEnv* env = nullptr;
    const jint get_env_result = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (get_env_result == JNI_EDETACHED) {
        if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
            return OMNIBLE_STATUS_OPERATION_FAILED;
        }
    } else if (get_env_result != JNI_OK) {
        return OMNIBLE_STATUS_OPERATION_FAILED;
    }
    if (env != nullptr && env->ExceptionCheck()) {
        // JNI_OnLoad can run before application classes are visible to the
        // loader; a pending lookup exception here must not poison later calls.
        env->ExceptionClear();
    }
    return OMNIBLE_STATUS_OK;
}
#endif  // defined(__ANDROID__)

OmniBleStatus omnible_create(OmniBleHandle* out_handle) {
    if (out_handle == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    try {
        ConfigureOmniBleDiagnosticLogging();
        *out_handle = new Session();
        return OMNIBLE_STATUS_OK;
    } catch (const std::bad_alloc&) {
        *out_handle = nullptr;
        return OMNIBLE_STATUS_OPERATION_FAILED;
    }
}

void omnible_destroy(OmniBleHandle handle) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return;
    }

    {
        std::lock_guard<std::mutex> guard(session->mutex);
        try {
            DisconnectUnlocked(*session);
        } catch (...) {
        }
        ReleaseSnapshotLeaseUnlocked(*session);
    }
    delete session;
}

OmniBleStatus omnible_connect_by_name(OmniBleHandle handle, const char* device_name, int scan_timeout_ms) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    return ConnectImpl(*session, device_name, scan_timeout_ms,
                       [](ApiPeripheral& peripheral, const std::string& target) {
                           return NormalizeLower(peripheral.identifier()) == NormalizeLower(target);
                       },
                       "device name");
}

OmniBleStatus omnible_connect_by_address(OmniBleHandle handle, const char* device_address,
                                           int scan_timeout_ms) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    return ConnectImpl(*session, device_address, scan_timeout_ms,
                       [](ApiPeripheral& peripheral, const std::string& target) {
                           return NormalizeAddress(peripheral.address()) == NormalizeAddress(target);
                       },
                       "device address");
}

OmniBleStatus omnible_connect_from_scan_snapshot(OmniBleHandle handle, OmniBleScanSnapshot snapshot,
                                                   size_t device_index) {
    Session* session = AsSession(handle);
    auto* snapshot_handle = AsScanSnapshotHandle(snapshot);
    if (!session || !snapshot_handle || !snapshot_handle->snapshot) return OMNIBLE_STATUS_INVALID_ARGUMENT;
    const auto shared_snapshot = snapshot_handle->snapshot;
    std::lock_guard<std::mutex> session_guard(session->mutex);
    struct Reservation {
        std::shared_ptr<ScanSnapshot> snapshot;
        size_t index;
        std::string address;
        bool owns;
        ~Reservation() {
            if (!owns) return;
            { std::lock_guard<std::mutex> guard(snapshot->mutex); snapshot->leased[index] = false; }
            { std::lock_guard<std::mutex> guard(g_snapshot_address_mutex); g_snapshot_active_addresses.erase(address); }
        }
    } reservation{shared_snapshot, device_index, std::string(), false};
    try {
        // Release a previous session lease before reserving the new identity.
        const auto disconnected = DisconnectUnlocked(*session);
        if (disconnected != OMNIBLE_STATUS_OK) return disconnected;
        DiscoveredPeripheral selected;
        {
            std::lock_guard<std::mutex> guard(shared_snapshot->mutex);
            if (device_index >= shared_snapshot->discovered.size()) {
                SetError(*session, "The scan snapshot device index is out of range.");
                return OMNIBLE_STATUS_INVALID_ARGUMENT;
            }
            selected = shared_snapshot->discovered[device_index];
            reservation.address = NormalizeAddress(selected.peripheral.address());
            std::lock_guard<std::mutex> address_guard(g_snapshot_address_mutex);
            if (shared_snapshot->leased[device_index] ||
                g_snapshot_active_addresses.count(reservation.address) != 0) {
                SetError(*session, "The device address is already in use by another snapshot connection.");
                return OMNIBLE_STATUS_OPERATION_FAILED;
            }
            g_snapshot_active_addresses.insert(reservation.address);
            shared_snapshot->leased[device_index] = true;
            reservation.owns = true;
        }
        session->recent_scan_results = {selected};
        session->recent_scan_timestamp = std::chrono::steady_clock::now();
        const auto status = ConnectImpl(*session, "scan snapshot device", 0,
                                        [](ApiPeripheral&, const std::string&) { return true; },
                                        "scan snapshot device");
        if (status == OMNIBLE_STATUS_OK) {
            session->active_snapshot = shared_snapshot;
            session->active_snapshot_device_index = device_index;
            session->active_snapshot_address = reservation.address;
            reservation.owns = false;
        }
        return status;
    } catch (const std::exception& ex) {
        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_disconnect(OmniBleHandle handle) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        return DisconnectUnlocked(*session);
    } catch (const std::exception& ex) {
        // Keep the peripheral and snapshot reservation for an explicit retry.
        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_is_connected(OmniBleHandle handle, int* connected) {
    Session* session = AsSession(handle);
    if (session == nullptr || connected == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        *connected = IsConnectedUnlocked(*session) ? 1 : 0;
        ClearError(*session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        *connected = 0;
        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_get_mtu(OmniBleHandle handle, uint16_t* mtu) {
    Session* session = AsSession(handle);
    if (session == nullptr || mtu == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        DiagnosticLogLazy("get-mtu",
                          [&]() { return "enter state=" + DescribePeripheralStateForLog(session->peripheral); });
        OmniBleStatus status = ValidateConnected(*session);
        if (status != OMNIBLE_STATUS_OK) {
            *mtu = 0;
            DiagnosticLogLazy("get-mtu", [&]() {
                return "validate-failed status=" + std::to_string(static_cast<int>(status)) + ", state=" +
                       DescribePeripheralStateForLog(session->peripheral);
            });
            return status;
        }
        *mtu = QueryCurrentMtu(*session);
        DiagnosticLogLazy("get-mtu", [&]() {
            return "success mtu=" + std::to_string(*mtu) + ", state=" +
                   DescribePeripheralStateForLog(session->peripheral);
        });
        ClearError(*session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        *mtu = 0;
        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_scan_devices(OmniBleHandle handle, int scan_timeout_ms, OmniBleDeviceInfo* items,
                                      size_t* item_count) {
    Session* session = AsSession(handle);
    if (session == nullptr || item_count == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        OmniBleStatus scan_status = OMNIBLE_STATUS_OK;
        auto discovered = (items == nullptr) ? ScanPeripherals(*session, scan_timeout_ms, &scan_status)
                                             : ScanPeripheralsWithReuse(*session, scan_timeout_ms, &scan_status);
        if (scan_status != OMNIBLE_STATUS_OK) {
            *item_count = 0;
            return scan_status;
        }

        auto collected = BuildDeviceInfoList(discovered);
        const size_t required = collected.size();

        if (items == nullptr) {
            *item_count = required;
            ClearError(*session);
            return OMNIBLE_STATUS_OK;
        }

        if (*item_count < required) {
            *item_count = required;
            SetError(*session, "The output array is too small for the available scan results.");
            return OMNIBLE_STATUS_BUFFER_TOO_SMALL;
        }

        for (size_t index = 0; index < required; ++index) {
            items[index] = collected[index];
        }

        *item_count = required;
        ClearError(*session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        *item_count = 0;
        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_scan_devices_realtime(OmniBleHandle handle, int scan_timeout_ms,
                                              OmniBleScanResultCallback callback, void* user_data,
                                              OmniBleDeviceInfo** out_items, size_t* out_item_count) {
    Session* session = AsSession(handle);
    if (session == nullptr || callback == nullptr || (out_items != nullptr && out_item_count == nullptr)) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    if (out_items != nullptr) {
        *out_items = nullptr;
    }
    if (out_item_count != nullptr) {
        *out_item_count = 0;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        OmniBleStatus scan_status = OMNIBLE_STATUS_OK;
        auto discovered = ScanPeripheralsInternal(*session, scan_timeout_ms, callback, user_data, &scan_status);
        if (scan_status != OMNIBLE_STATUS_OK) {
            return scan_status;
        }

        auto collected = BuildDeviceInfoList(discovered);
        const size_t required = collected.size();
        if (out_item_count != nullptr) {
            *out_item_count = required;
        }

        if (out_items == nullptr || required == 0) {
            ClearError(*session);
            return OMNIBLE_STATUS_OK;
        }

        // calloc/free is the pair promised by omnible_free_memory(); a new[] here
        // would be released with std::free() by every consumer.
        auto* allocated_items = static_cast<OmniBleDeviceInfo*>(
            std::calloc(required, sizeof(OmniBleDeviceInfo)));
        if (allocated_items == nullptr) {
            SetError(*session, "Failed to allocate memory for the realtime scan results.");
            if (out_item_count != nullptr) {
                *out_item_count = 0;
            }
            return OMNIBLE_STATUS_OPERATION_FAILED;
        }

        for (size_t index = 0; index < required; ++index) {
            allocated_items[index] = collected[index];
        }

        *out_items = allocated_items;
        ClearError(*session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        if (out_items != nullptr) {
            *out_items = nullptr;
        }
        if (out_item_count != nullptr) {
            *out_item_count = 0;
        }
        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_create_scan_snapshot(int scan_timeout_ms, OmniBleScanSnapshot* out_snapshot) {
    if (out_snapshot == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    *out_snapshot = nullptr;

    try {
        ConfigureOmniBleDiagnosticLogging();
        Session scan_session;
        OmniBleStatus scan_status = OMNIBLE_STATUS_OK;
        auto discovered = ScanPeripherals(scan_session, scan_timeout_ms, &scan_status);
        if (scan_status != OMNIBLE_STATUS_OK) {
            return scan_status;
        }

        auto snapshot = std::make_shared<ScanSnapshot>();
        snapshot->discovered = std::move(discovered);
        snapshot->leased.assign(snapshot->discovered.size(), false);

        auto* snapshot_handle = new ScanSnapshotHandle();
        snapshot_handle->snapshot = std::move(snapshot);
        *out_snapshot = static_cast<OmniBleScanSnapshot>(snapshot_handle);
        return OMNIBLE_STATUS_OK;
    } catch (const std::bad_alloc&) {
        return OMNIBLE_STATUS_OPERATION_FAILED;
    } catch (const std::exception&) {
        return OMNIBLE_STATUS_OPERATION_FAILED;
    }
}

OmniBleStatus omnible_get_scan_snapshot_devices(OmniBleScanSnapshot snapshot, OmniBleDeviceInfo* items,
                                                  size_t* item_count) {
    ScanSnapshotHandle* snapshot_handle = AsScanSnapshotHandle(snapshot);
    if (snapshot_handle == nullptr || snapshot_handle->snapshot == nullptr || item_count == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    // Copy the handles under the lock, then query the backend outside it:
    // peripheral.info() can block, and a retry rescan would otherwise wait on
    // the snapshot mutex while this caller is talking to the radio.
    std::vector<ApiPeripheral> peripherals;
    {
        std::lock_guard<std::mutex> guard(snapshot_handle->snapshot->mutex);
        const size_t required = snapshot_handle->snapshot->discovered.size();
        if (items == nullptr) {
            *item_count = required;
            return OMNIBLE_STATUS_OK;
        }
        if (*item_count < required) {
            *item_count = required;
            return OMNIBLE_STATUS_BUFFER_TOO_SMALL;
        }
        peripherals.reserve(required);
        for (size_t index = 0; index < required; ++index) {
            peripherals.push_back(snapshot_handle->snapshot->discovered[index].peripheral);
        }
    }

    try {
        for (size_t index = 0; index < peripherals.size(); ++index) {
            CopyPeripheralToDeviceInfo(peripherals[index], &items[index]);
        }
        *item_count = peripherals.size();
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception&) {
        *item_count = 0;
        return OMNIBLE_STATUS_OPERATION_FAILED;
    }
}

extern "C++" {
size_t MergeSnapshotEntries(ScanSnapshot& snapshot, const std::vector<DiscoveredPeripheral>& fresh,
                              size_t* missing_count) {
    std::lock_guard<std::mutex> guard(snapshot.mutex);
    const auto now = std::chrono::steady_clock::now();
    snapshot.missing_scans.resize(snapshot.discovered.size(), 0);
    snapshot.last_seen.resize(snapshot.discovered.size(), now);
    size_t refreshed = 0;
    size_t missing = 0;
    for (size_t index = 0; index < snapshot.discovered.size(); ++index) {
        const auto address = NormalizeAddress(snapshot.discovered[index].peripheral.address());
        const auto found = std::find_if(fresh.begin(), fresh.end(), [&](const DiscoveredPeripheral& entry) {
            return NormalizeAddress(entry.peripheral.address()) == address;
        });
        if (found == fresh.end()) {
            ++snapshot.missing_scans[index];
            ++missing;
        } else if (!snapshot.leased[index]) {
            snapshot.discovered[index] = *found;
            snapshot.missing_scans[index] = 0;
            snapshot.last_seen[index] = now;
            ++refreshed;
        }
        DiagnosticLogLazy("snapshot-refresh", [&]() {
            return "device_index=" + std::to_string(index) + " address=" + address +
                   " visible=" + std::to_string(found != fresh.end()) +
                   " leased=" + std::to_string(snapshot.leased[index]) +
                   " missing_scans=" + std::to_string(snapshot.missing_scans[index]);
        });
    }
    if (missing_count) *missing_count = missing;
    return refreshed;
}

}  // extern C++

OmniBleStatus omnible_refresh_scan_snapshot(OmniBleScanSnapshot snapshot, int scan_timeout_ms,
                                              size_t* refreshed_count, size_t* missing_count) {
    if (refreshed_count) *refreshed_count = 0;
    if (missing_count) *missing_count = 0;
    auto* handle = AsScanSnapshotHandle(snapshot);
    if (!handle || !handle->snapshot) return OMNIBLE_STATUS_INVALID_ARGUMENT;
    try {
        Session scan_session;
        OmniBleStatus status = OMNIBLE_STATUS_OK;
        const auto fresh = ScanPeripherals(scan_session, scan_timeout_ms, &status);
        if (status != OMNIBLE_STATUS_OK) return status;
        const auto refreshed = MergeSnapshotEntries(*handle->snapshot, fresh, missing_count);
        if (refreshed_count) *refreshed_count = refreshed;
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception&) { return OMNIBLE_STATUS_OPERATION_FAILED; }
}

void omnible_destroy_scan_snapshot(OmniBleScanSnapshot snapshot) {
    delete AsScanSnapshotHandle(snapshot);
}

extern "C++" {
struct BatchIpOutcome {
    OmniBleStatus status = OMNIBLE_STATUS_TIMEOUT;
    std::string reason;
    bool has_device_result = false;
    OmniBleIpResponse response{};
    bool has_unattributed_wifi_failure = false;
    OmniBleWifiConfigResponse wifi_failure{};
};

struct BatchIpPollState {
    BatchIpOutcome outcome;
    std::chrono::steady_clock::time_point started;
    std::chrono::steady_clock::time_point deadline;
    std::chrono::steady_clock::time_point next_query;
    uint32_t backoff = kBatchIpPollBackoffMinMs;
    uint32_t stagger = 0;
    uint32_t malformed_count = 0, io_failures = 0, confirmation_queries = 0;
    bool complete = false;
};

BatchIpPollState StartBatchIpPolling(OmniBleHandle handle, size_t device_index, int timeout_ms,
                                      std::chrono::steady_clock::time_point accepted_at,
                                      std::chrono::steady_clock::time_point window_started_at) {
    BatchIpPollState state;
    state.started = window_started_at;
    state.deadline = window_started_at + std::chrono::milliseconds(timeout_ms);
    state.next_query = accepted_at + std::chrono::milliseconds(kBatchIpInitialQueryDelayMs);
    state.stagger = static_cast<uint32_t>((device_index % kBatchIpPollBackoffMaxMs) *
                                          kBatchIpPollStaggerStepMs % kBatchIpPollBackoffMaxMs);
    DiagnosticLogLazy("batch-ip-wait", [&]() {
        return ProtocolTraceContext(*AsSession(handle)) + " stage=begin limit_ms=" + std::to_string(timeout_ms) +
               " accepted_to_poll_ms=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                   window_started_at - accepted_at).count());
    });
    return state;
}

// One scheduling turn issues at most one A002 transaction. The caller visits
// the other devices before revisiting this state; no per-device wait loop here.
void PollBatchDeviceIpOnce(OmniBleHandle handle, OmniBleBatchProvisionResult& result,
                            BatchIpPollState& state) {
    if (state.complete) return;
    auto& outcome = state.outcome;
    auto finish = [&](OmniBleStatus status) {
        outcome.status = status;
        state.complete = true;
        result.ip_elapsed_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - state.started).count());
    };
    const auto now = std::chrono::steady_clock::now();
    if (now >= state.deadline) {
        if (outcome.has_unattributed_wifi_failure) {
            outcome.reason = std::string("A002 deadline expired with an unattributed A001 failure: ") + outcome.wifi_failure.reason;
            finish(OMNIBLE_STATUS_PROTOCOL_ERROR);
        } else {
            outcome.reason = "Timed out waiting for an IP address in the batch IP phase. " + outcome.reason;
            finish(OMNIBLE_STATUS_TIMEOUT);
        }
        return;
    }
    if (now < state.next_query) return;
    // The IP window gates new queries, not the completion of an in-flight one.
    // Keep the full transaction timeout even when this query crosses the cutoff.
    OmniBleIpResponse response{};
    const auto status = omnible_request_ip(handle, kBatchIpRequestTimeoutMs, &response);
    IpFrameKind kind;
    OmniBleWifiConfigResponse stale{};
    std::string error;
    {
        auto* session = AsSession(handle);
        std::lock_guard<std::mutex> guard(session->mutex);
        kind = session->ip_frame_kind;
        stale = session->stale_wifi_response;
        error = session->last_error;
    }
    if (status == OMNIBLE_STATUS_OK) {
        outcome.has_device_result = true;
        outcome.response = response;
        result.ip_result = response.result;
        state.io_failures = state.malformed_count = state.confirmation_queries = 0;
        outcome.has_unattributed_wifi_failure = false;
        if (response.result == OMNIBLE_IP_RESULT_SUCCESS) {
            CopyStringToFixed(response.ip, result.ip);
            outcome.reason.clear();
            finish(OMNIBLE_STATUS_OK);
            return;
        }
        if (response.result != OMNIBLE_IP_RESULT_CONFIGURING) {
            outcome.reason = response.reason[0] ? response.reason : "Device reported Wi-Fi provisioning failure.";
            finish(OMNIBLE_STATUS_REMOTE_ERROR);
            return;
        }
        outcome.reason.clear();
        state.next_query = std::chrono::steady_clock::now() + std::chrono::milliseconds(state.backoff + state.stagger);
        state.backoff = std::min<uint32_t>(state.backoff * 2, kBatchIpPollBackoffMaxMs);
        return;
    }
    outcome.reason = error.empty() ? "Failed to query the device IP address." : error;
    if (kind == IpFrameKind::StaleFailure) {
        outcome.has_unattributed_wifi_failure = true;
        outcome.wifi_failure = stale;
    }
    // No wire request IDs: a delayed A001 failure requires bounded A002 confirmation.
    if (outcome.has_unattributed_wifi_failure && ++state.confirmation_queries > 3) {
        outcome.reason = std::string("A001 failure could not be attributed by A002 confirmation: ") + outcome.wifi_failure.reason;
        finish(OMNIBLE_STATUS_PROTOCOL_ERROR);
        return;
    }
    if (status == OMNIBLE_STATUS_PROTOCOL_ERROR) {
        state.io_failures = 0;
        if (kind == IpFrameKind::Malformed && ++state.malformed_count >= 3) {
            finish(OMNIBLE_STATUS_PROTOCOL_ERROR);
            return;
        }
    } else if (status == OMNIBLE_STATUS_OPERATION_FAILED || status == OMNIBLE_STATUS_TIMEOUT) {
        if (++state.io_failures >= 3) { finish(status); return; }
    } else { finish(status); return; }
    DiagnosticLogLazy("batch-ip-wait", [&]() {
        return ProtocolTraceContext(*AsSession(handle)) + " stage=retry status=" + std::to_string(status) +
               " response_class=" + std::to_string(static_cast<int>(kind)) +
               " io_failures=" + std::to_string(state.io_failures) + " malformed=" + std::to_string(state.malformed_count) +
               " confirmation_queries=" + std::to_string(state.confirmation_queries);
    });
    state.next_query = std::chrono::steady_clock::now() + std::chrono::milliseconds(kReadPollIntervalMs);
}

// Independent device workers use this loop; the shared round-robin scheduler
// calls PollBatchDeviceIpOnce directly.
BatchIpOutcome PollBatchDeviceIp(OmniBleHandle handle, OmniBleBatchProvisionResult& result,
                                 size_t device_index, int timeout_ms,
                                 std::chrono::steady_clock::time_point accepted_at,
                                 std::chrono::steady_clock::time_point window_started_at = {}) {
    if (window_started_at == std::chrono::steady_clock::time_point{}) window_started_at = accepted_at;
    auto state = StartBatchIpPolling(handle, device_index, timeout_ms, accepted_at, window_started_at);
    uint64_t round = 0;
    while (!state.complete) {
        if (std::chrono::steady_clock::now() >= std::min(state.next_query, state.deadline)) {
            ++round;
            DiagnosticLogLazy("batch-ip-round", [&]() {
                return "batch_id=" + std::to_string(AsSession(handle)->diagnostic_batch_id) +
                       " ip_mode=independent round=" + std::to_string(round) +
                       " device_index=" + std::to_string(device_index);
            });
            PollBatchDeviceIpOnce(handle, result, state);
        }
        if (!state.complete) std::this_thread::sleep_until(std::min(state.next_query, state.deadline));
    }
    return state.outcome;
}

}  // extern C++

/* One ATT transaction on the fixed protocol characteristic; healthy links answer
 * in well under a second, dead links fail here instead of mid-A001. The probe
 * data is discarded, so a stale buffered value is harmless. */
OmniBleStatus ProbeBatchLinkAfterConnect(Session& session, uint64_t batch_id, size_t device_index) {
    DiagnosticTrace("batch-link-probe", "batch_id=" + std::to_string(batch_id) +
                                            " device_index=" + std::to_string(device_index) + " stage=begin");
    std::lock_guard<std::mutex> guard(session.mutex);
#if defined(_WIN32)
    ApiOperationBudget budget(std::chrono::steady_clock::now() +
        std::chrono::milliseconds(kBatchLinkProbeTimeoutMs));
#endif
    uint8_t* probe_data = nullptr;
    size_t probe_size = 0;
    const OmniBleStatus status = ReadCharacteristicUnlocked(session, kFixedProtocolServiceUuid,
                                                              kFixedProtocolCharacteristicUuid, &probe_data,
                                                              &probe_size);
    std::free(probe_data);
    DiagnosticLogLazy("batch-link-probe", [&]() {
        return "batch_id=" + std::to_string(batch_id) + " device_index=" + std::to_string(device_index) +
               " stage=complete status=" + std::to_string(static_cast<int>(status)) + " bytes=" +
               std::to_string(probe_size) + " error=" + ::OmniBle::Diagnostics::Quote(status == OMNIBLE_STATUS_OK
                                                                                   ? ""
                                                                                   : session.last_error);
    });
    return status;
}

/* Serialized so parallel workers never run adapter discovery against each other;
 * retries are rare, so the lock is not a throughput concern. The rescan only
 * refreshes the snapshot entry when the device is visible; a single missed scan
 * window does not abort the retry, because a weak-signal device can simply fall
 * outside one window while still being connectable at its known address. A
 * device that misses kBatchConnectAbortMissingScans consecutive windows is
 * treated as gone and the caller stops retrying: further connect attempts only
 * stall the batch. Returns the target device's consecutive missed-scan count. */
uint32_t RescanBatchDeviceForRetry(Session& session, ScanSnapshot& shared_snapshot, size_t device_index,
                                   const std::string& address, uint64_t batch_id) {
    static std::mutex rescan_mutex;
    std::lock_guard<std::mutex> guard(rescan_mutex);
    OmniBleStatus scan_status = OMNIBLE_STATUS_OK;
    // The cache belongs to the snapshot being retried, so a destroyed snapshot
    // releases the peripheral handles it retained and unrelated batches never
    // inherit each other's scan results.
    std::vector<DiscoveredPeripheral>* cached = nullptr;
    std::chrono::steady_clock::time_point last_scan{};
    {
        std::lock_guard<std::mutex> snapshot_guard(shared_snapshot.mutex);
        cached = &shared_snapshot.rescan_cache;
        last_scan = shared_snapshot.last_rescan;
    }
    const bool reuse = last_scan != std::chrono::steady_clock::time_point{} &&
        std::chrono::steady_clock::now() - last_scan < std::chrono::milliseconds(kBatchRetryRescanTimeoutMs);
    if (!reuse) {
        // Peer workers hold the shared Windows adapter lock while connecting.
        // A retry rescan must not queue as a pending writer because that blocks
        // new connection readers behind it. Scan only when the adapter is free.
        std::vector<DiscoveredPeripheral> fresh =
            ScanPeripherals(session, kBatchRetryRescanTimeoutMs, &scan_status, false);
        if (scan_status == OMNIBLE_STATUS_OK) {
            std::lock_guard<std::mutex> snapshot_guard(shared_snapshot.mutex);
            shared_snapshot.rescan_cache = std::move(fresh);
            shared_snapshot.last_rescan = std::chrono::steady_clock::now();
            cached = &shared_snapshot.rescan_cache;
        }
    }
    if (scan_status != OMNIBLE_STATUS_OK) {
        DiagnosticLogLazy("batch-rescan", [&]() {
            return "batch_id=" + std::to_string(batch_id) + " device_index=" + std::to_string(device_index) +
                   " address=" + address + " stage=skipped scan_reused=" + std::to_string(reuse) +
                   " action=retry-known-address";
        });
        return 0;
    }
    size_t missing = 0;
    const auto refreshed = MergeSnapshotEntries(shared_snapshot, *cached, &missing);
    uint32_t device_missing_scans = 0;
    {
        std::lock_guard<std::mutex> device_guard(shared_snapshot.mutex);
        if (device_index < shared_snapshot.missing_scans.size()) {
            device_missing_scans = shared_snapshot.missing_scans[device_index];
        }
    }
    DiagnosticLogLazy("batch-rescan", [&]() {
        return "batch_id=" + std::to_string(batch_id) + " device_index=" + std::to_string(device_index) +
               " address=" + address + " stage=complete scan_reused=" + std::to_string(reuse) +
               " refreshed=" + std::to_string(refreshed) + " missing=" + std::to_string(missing) +
               " device_missing_scans=" + std::to_string(device_missing_scans) +
               " action=retry-known-address";
    });
    return device_missing_scans;
}

OmniBleStatus omnible_provision_wifi_batch(
    OmniBleScanSnapshot snapshot, const OmniBleBatchProvisionRequest* request,
    OmniBleBatchProvisionResult* out_results, size_t* out_result_count,
    OmniBleBatchProvisionCallback callback, void* user_data) {
    if (out_result_count == nullptr || request == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    if (request->device_indices == nullptr || request->device_count == 0 || request->ssid == nullptr ||
        request->password == nullptr) {
        *out_result_count = 0;
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    if (out_results != nullptr && *out_result_count < request->device_count) {
        *out_result_count = 0;
        return OMNIBLE_STATUS_BUFFER_TOO_SMALL;
    }

    ScanSnapshotHandle* snapshot_handle = AsScanSnapshotHandle(snapshot);
    if (snapshot_handle == nullptr || snapshot_handle->snapshot == nullptr) {
        *out_result_count = 0;
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    size_t snapshot_count = 0;
    OmniBleStatus status = omnible_get_scan_snapshot_devices(snapshot, nullptr, &snapshot_count);
    if (status != OMNIBLE_STATUS_OK) {
        *out_result_count = 0;
        return status;
    }

    std::vector<OmniBleDeviceInfo> devices(snapshot_count);
    status = omnible_get_scan_snapshot_devices(snapshot, devices.data(), &snapshot_count);
    if (status != OMNIBLE_STATUS_OK) {
        *out_result_count = 0;
        return status;
    }

    const size_t device_count = request->device_count;
    std::vector<size_t> selected(request->device_indices, request->device_indices + device_count);
    for (size_t index = 0; index < selected.size(); ++index) {
        if (selected[index] >= devices.size() ||
            std::find(selected.begin(), selected.begin() + static_cast<std::ptrdiff_t>(index), selected[index]) !=
                selected.begin() + static_cast<std::ptrdiff_t>(index)) {
            *out_result_count = 0;
            return OMNIBLE_STATUS_INVALID_ARGUMENT;
        }
    }

    const size_t requested_limit = ResolveBatchConnectionLimit(request->connection_limit);
    const size_t connection_limit = std::min(selected.size(), requested_limit);
    const bool round_robin_ip = connection_limit < selected.size();
    const uint32_t retry_count = kBatchConnectionRetryCount;
    const char* ssid = request->ssid;
    const char* password = request->password;
    const int wifi_response_timeout_ms = 0;
    const int ip_wait_timeout_ms = kDefaultBatchIpWaitTimeoutMs;
    const auto batch_started_at = std::chrono::steady_clock::now();
    const uint64_t batch_id = g_diagnostic_batch_id.fetch_add(1);
    std::atomic<bool> any_failure(false);

    DiagnosticLogLazy("batch", [&]() {
        return "batch_id=" + std::to_string(batch_id) + " stage=begin devices=" + std::to_string(selected.size()) +
               " connect_mode=" + (connection_limit <= 1 ? "serial" : "parallel") +
               " connect_limit=" + std::to_string(connection_limit) +
               " ip_mode=" + (round_robin_ip ? "round-robin" : "independent") +
               " ip_barrier=" + (round_robin_ip ? "all-devices" : "none") +
               " connection_retries=" + std::to_string(retry_count) +
               " ip_wait_limit_ms=" + std::to_string(ip_wait_timeout_ms);
    });

    auto elapsed_ms = [&batch_started_at]() {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                          std::chrono::steady_clock::now() - batch_started_at)
                                          .count());
    };
    auto report = [callback, user_data, batch_id](const OmniBleBatchProvisionResult& result) {
        DiagnosticLogLazy("batch-progress", [&]() {
            return "batch_id=" + std::to_string(batch_id) + " device_index=" + std::to_string(result.device_index) +
                   " name=" + ::OmniBle::Diagnostics::Quote(result.device.device_name) +
                   " address=" + result.device.device_address + " state=" + std::to_string(result.state) +
                   " status=" + std::to_string(result.status) + " queue_ms=" + std::to_string(result.queue_elapsed_ms) +
                   " connect_ms=" + std::to_string(result.connect_elapsed_ms) +
                   " configure_ms=" + std::to_string(result.configure_elapsed_ms) +
                   " ip_ms=" + std::to_string(result.ip_elapsed_ms) + " total_ms=" + std::to_string(result.total_elapsed_ms) +
                   " ip=" + ::OmniBle::Diagnostics::Quote(result.ip) +
                   " reason=" + ::OmniBle::Diagnostics::Quote(result.reason);
        });
        if (callback == nullptr) {
            return;
        }
        try {
            callback(&result, user_data);
        } catch (...) {
            // Do not allow an application callback to terminate a batch worker.
        }
    };
    auto make_result = [&devices](size_t device_index, OmniBleBatchProvisionState state) {
        OmniBleBatchProvisionResult result{};
        result.device_index = device_index;
        result.device = devices[device_index];
        result.state = state;
        result.status = OMNIBLE_STATUS_OK;
        return result;
    };

    for (const size_t device_index : selected) {
        OmniBleBatchProvisionResult result = make_result(device_index, OMNIBLE_BATCH_PROVISION_QUEUED);
        report(result);
    }

    // With fewer workers than devices, retain all accepted sessions until the
    // global setup barrier. Otherwise each worker polls its device independently.
    using BatchSession = std::unique_ptr<Session, void(*)(Session*)>;
    struct ConfiguredDevice {
        size_t queue_position;
        std::chrono::steady_clock::time_point started;
        std::chrono::steady_clock::time_point accepted_at;
        OmniBleBatchProvisionResult result;
        BatchSession session;
    };
    std::vector<ConfiguredDevice> configured;
    if (round_robin_ip) configured.reserve(selected.size());
    std::mutex configured_mutex;
    // Terminal results for every selected device, in selection order. Only
    // finish_device writes entries, so no extra synchronization is required.
    std::vector<OmniBleBatchProvisionResult> final_results(selected.size());
    auto finish_device = [&](OmniBleBatchProvisionResult& result, BatchSession& owned,
                              std::chrono::steady_clock::time_point started, size_t queue_position) {
        if (owned) {
            const auto cleanup_started = std::chrono::steady_clock::now();
            const auto cleanup_status = omnible_disconnect(owned.get());
            if (cleanup_status != OMNIBLE_STATUS_OK) {
                std::string reason;
                { std::lock_guard<std::mutex> guard(owned->mutex); reason = owned->last_error; }
                if (result.status == OMNIBLE_STATUS_OK) {
                    result.state = OMNIBLE_BATCH_PROVISION_FAILED;
                    result.status = cleanup_status;
                    CopyStringToFixed(reason, result.reason);
                } else CopyStringToFixed(std::string(result.reason) + " Cleanup: " + reason, result.reason);
            }
            DiagnosticLogLazy("batch-disconnect", [&]() {
                return "batch_id=" + std::to_string(batch_id) + " device_index=" + std::to_string(result.device_index) +
                       " status=" + std::to_string(cleanup_status) + " elapsed_ms=" +
                       std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - cleanup_started).count());
            });
            owned.reset();
        }
        result.total_elapsed_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started).count());
        if (result.state != OMNIBLE_BATCH_PROVISION_SUCCEEDED) any_failure = true;
        report(result);
        final_results[queue_position] = result;
    };
    auto apply_ip_outcome = [](OmniBleBatchProvisionResult& result, const BatchIpOutcome& outcome) {
        result.status = outcome.status;
        result.state = result.status == OMNIBLE_STATUS_OK ? OMNIBLE_BATCH_PROVISION_SUCCEEDED
                                                           : OMNIBLE_BATCH_PROVISION_FAILED;
        if (outcome.has_unattributed_wifi_failure) result.wifi_result = outcome.wifi_failure.result;
        CopyStringToFixed(outcome.reason, result.reason);
    };
    auto provision_one = [&](size_t device_index, size_t queue_position) {
        auto started = std::chrono::steady_clock::now();
        auto result = make_result(device_index, OMNIBLE_BATCH_PROVISION_CONNECTING);
        std::chrono::steady_clock::time_point connect_started{};
        std::chrono::steady_clock::time_point ip_started{};
        BatchSession owned(nullptr, [](Session* p) { omnible_destroy(p); });
        auto fail = [&](OmniBleStatus failure, const std::string& reason) {
            result.state = OMNIBLE_BATCH_PROVISION_FAILED;
            result.status = failure == OMNIBLE_STATUS_OK ? OMNIBLE_STATUS_OPERATION_FAILED : failure;
            CopyStringToFixed(reason.empty() ? "Wi-Fi provisioning failed." : reason, result.reason);
        };
        auto last_error = [&]() {
            if (!owned) return std::string("Failed to create a BLE session.");
            std::lock_guard<std::mutex> guard(owned->mutex);
            return owned->last_error;
        };
        auto finish = [&]() { finish_device(result, owned, started, queue_position); };
        try {
            started = std::chrono::steady_clock::now();
            result.queue_elapsed_ms = elapsed_ms();
            report(result);
            OmniBleHandle handle = nullptr;
            auto device_status = omnible_create(&handle);
            owned.reset(AsSession(handle));
            if (owned) owned->diagnostic_batch_id = batch_id;
            // Stagger concurrent direct-connect attempts so the platform BLE
            // stack is not asked for more simultaneous connections than it can
            // hand out at once. Android drops connections beyond its ceiling;
            // Windows serializes them on one MTA thread and one controller, so
            // a small step lets each device clear its acquire/discovery hand-off
            // first. The first worker starts immediately; each subsequent worker
            // waits one step. This runs inside the per-device budget so it does
            // not extend the overall batch wall time meaningfully.
            if (kBatchConnectStaggerBaseMs > 0) {
                if (queue_position > 0) {
                const auto stagger_ms = kBatchConnectStaggerBaseMs *
                    static_cast<uint32_t>(std::min(queue_position, static_cast<size_t>(7)));
                DiagnosticLogLazy("batch-connect-stagger", [&]() {
                    return "batch_id=" + std::to_string(batch_id) + " device_index=" +
                           std::to_string(device_index) + " queue_position=" + std::to_string(queue_position) +
                           " stagger_ms=" + std::to_string(stagger_ms);
                });
                std::this_thread::sleep_for(std::chrono::milliseconds(stagger_ms));
                }
            }
            connect_started = std::chrono::steady_clock::now();
            std::string connection_error;
            if (device_status == OMNIBLE_STATUS_OK) {
                // Retry count is still honored, but all Windows retries, rescans,
                // backoff and probes share a conservative 60 s device budget.
#if defined(_WIN32)
                const auto connect_deadline = connect_started + std::chrono::seconds(60);
                ApiOperationBudget connect_budget(connect_deadline);
#endif
                for (uint64_t attempt = 0; attempt <= static_cast<uint64_t>(retry_count); ++attempt) {
#if defined(_WIN32)
                    CheckApiOperationBudget();
#endif
                    const auto attempt_started = std::chrono::steady_clock::now();
                    DiagnosticLogLazy("batch-connect", [&]() {
                        return "batch_id=" + std::to_string(batch_id) + " device_index=" + std::to_string(device_index) +
                               " address=" + devices[device_index].device_address + " stage=begin attempt=" + std::to_string(attempt + 1);
                    });
                    device_status = omnible_connect_from_scan_snapshot(handle, snapshot, device_index);
                    if (device_status == OMNIBLE_STATUS_OK)
                        device_status = ProbeBatchLinkAfterConnect(*owned, batch_id, device_index);
                    DiagnosticLogLazy("batch-connect", [&]() {
                        return "batch_id=" + std::to_string(batch_id) + " device_index=" + std::to_string(device_index) +
                               " stage=complete attempt=" + std::to_string(attempt + 1) + " status=" + std::to_string(device_status) +
                               " elapsed_ms=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - attempt_started).count());
                    });
                    if (device_status == OMNIBLE_STATUS_OK) break;
                    connection_error = last_error();
                    omnible_disconnect(handle);
                    if (attempt < retry_count) {
                        // The rescan runs before the backoff so an aborted retry
                        // exits right after the scan window instead of leaving a
                        // backoff tail that would delay the shared setup barrier.
                        const uint32_t device_missing_scans = RescanBatchDeviceForRetry(
                            *owned, *snapshot_handle->snapshot, device_index,
                            devices[device_index].device_address, batch_id);
                        if (device_missing_scans >= kBatchConnectAbortMissingScans) {
                            connection_error +=
                                "; gave up after the device missed " + std::to_string(device_missing_scans) +
                                " consecutive rescans (it likely stopped advertising)";
                            DiagnosticLogLazy("batch-connect", [&]() {
                                return "batch_id=" + std::to_string(batch_id) +
                                       " device_index=" + std::to_string(device_index) +
                                       " address=" + devices[device_index].device_address +
                                       " stage=abort-missing missing_scans=" +
                                       std::to_string(device_missing_scans);
                            });
                            break;
                        }
#if defined(_WIN32)
                        CheckApiOperationBudget();
#endif
                        const auto backoff = std::chrono::milliseconds(std::min<uint32_t>(
                            kBatchConnectRetryBackoffBaseMs << static_cast<uint32_t>(std::min<uint64_t>(attempt, 3)),
                            kBatchConnectRetryBackoffMaxMs));
#if defined(_WIN32)
                        std::this_thread::sleep_until(std::min(std::chrono::steady_clock::now() + backoff, connect_deadline));
#else
                        std::this_thread::sleep_for(backoff);
#endif
                    }
                }
            }
            result.connect_elapsed_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - connect_started).count());
            if (device_status != OMNIBLE_STATUS_OK) {
                fail(device_status, connection_error.empty() ? last_error() : connection_error);
                finish();
                return;
            }
            result.state = OMNIBLE_BATCH_PROVISION_PROVISIONING;
            result.total_elapsed_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started).count());
            report(result);
            OmniBleWifiConfigResponse wifi{};
            const auto configure_started = std::chrono::steady_clock::now();
            device_status = omnible_configure_wifi(handle, ssid, password, wifi_response_timeout_ms, &wifi);
            const auto accepted_at = std::chrono::steady_clock::now();
            result.configure_elapsed_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                accepted_at - configure_started).count());
            result.wifi_result = wifi.result;
            if (device_status != OMNIBLE_STATUS_OK || wifi.result != 0) {
                fail(device_status == OMNIBLE_STATUS_OK ? OMNIBLE_STATUS_REMOTE_ERROR : device_status,
                     device_status == OMNIBLE_STATUS_OK ? wifi.reason : last_error());
                finish();
                return;
            }
            if (round_robin_ip) {
                // Release the worker for the next connection/A001 task, while
                // retaining this link for polling after all setup tasks finish.
                std::lock_guard<std::mutex> guard(configured_mutex);
                configured.push_back(ConfiguredDevice{queue_position, started, accepted_at, result, std::move(owned)});
            } else {
                ip_started = accepted_at;
                result.state = OMNIBLE_BATCH_PROVISION_REQUESTING_IP;
                result.total_elapsed_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                    ip_started - started).count());
                report(result);
                DiagnosticLogLazy("batch", [&]() {
                    return "batch_id=" + std::to_string(batch_id) + " stage=ip-begin ip_mode=independent device_index=" +
                           std::to_string(device_index);
                });
                const auto outcome = PollBatchDeviceIp(handle, result, device_index, ip_wait_timeout_ms,
                                                       accepted_at, ip_started);
                apply_ip_outcome(result, outcome);
                finish();
            }
            return;
        } catch (const std::exception& error) {
            if (connect_started != std::chrono::steady_clock::time_point{} && result.connect_elapsed_ms == 0)
                result.connect_elapsed_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - connect_started).count());
            const auto status = owned ? MapException(*owned, error) : OMNIBLE_STATUS_OPERATION_FAILED;
            fail(status, error.what());
        } catch (...) {
            fail(OMNIBLE_STATUS_OPERATION_FAILED, "Unexpected exception while provisioning the device.");
        }
        if (ip_started != std::chrono::steady_clock::time_point{})
            result.ip_elapsed_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - ip_started).count());
        finish();
    };

    std::atomic<size_t> next_position{0};
    auto run_worker = [&]() {
        for (;;) {
            const size_t position = next_position.fetch_add(1);
            if (position >= selected.size()) return;
            provision_one(selected[position], position);
        }
    };
    std::vector<std::thread> workers;
    try {
        workers.reserve(connection_limit - 1);
        // The calling thread is also a worker. If thread creation fails, it
        // drains the same queue without exceeding the configured worker limit.
        for (size_t i = 1; i < connection_limit; ++i) workers.emplace_back(run_worker);
    } catch (...) {}
    run_worker();
    for (auto& worker : workers) if (worker.joinable()) worker.join();

    if (round_robin_ip) {
        std::sort(configured.begin(), configured.end(), [](const ConfiguredDevice& lhs, const ConfiguredDevice& rhs) {
            return lhs.queue_position < rhs.queue_position;
        });
        const auto ip_started_at = std::chrono::steady_clock::now();
        DiagnosticLogLazy("batch", [&]() {
            return "batch_id=" + std::to_string(batch_id) + " stage=ip-begin setup_completed=" +
                   std::to_string(selected.size()) + " configured=" + std::to_string(configured.size()) +
                   " ip_mode=round-robin setup_phase_ms=" + std::to_string(elapsed_ms());
        });
        std::vector<BatchIpPollState> poll_states;
        poll_states.reserve(configured.size());
        for (auto& device : configured) {
            device.result.state = OMNIBLE_BATCH_PROVISION_REQUESTING_IP;
            device.result.total_elapsed_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - device.started).count());
            report(device.result);
            poll_states.push_back(StartBatchIpPolling(device.session.get(), device.result.device_index,
                                                      ip_wait_timeout_ms, device.accepted_at, ip_started_at));
        }
        size_t pending = configured.size();
        uint64_t round = 0;
        size_t last_query_position = configured.size();
        std::chrono::steady_clock::time_point last_query_finished_at{};
        // Start the first round when every accepted device has settled. This
        // keeps the first pass in selection order even if A001 timings differ.
        auto first_round_at = ip_started_at;
        for (const auto& state : poll_states) first_round_at = std::max(first_round_at, state.next_query);
        if (pending != 0) std::this_thread::sleep_until(std::min(first_round_at, poll_states.front().deadline));
        while (pending != 0) {
            ++round;
            auto next_wake = std::chrono::steady_clock::time_point::max();
            for (size_t i = 0; i < configured.size(); ++i) {
                auto& state = poll_states[i];
                if (state.complete) continue;
                auto& device = configured[i];
                auto& result = device.result;
                bool query_started = false;
                try {
                    const auto now = std::chrono::steady_clock::now();
                    if (now >= std::min(state.next_query, state.deadline)) {
                        // Switching devices on this thread needs a quiet gap,
                        // including across rounds. Existing idle time counts.
                        if (now < state.deadline && last_query_position != configured.size() &&
                            last_query_position != i) {
                            std::this_thread::sleep_until(std::min(state.deadline,
                                last_query_finished_at + std::chrono::milliseconds(kBatchIpDeviceSwitchDelayMs)));
                        }
                        // The gap may reach the cutoff; the polling helper then
                        // finishes the device without starting another request.
                        query_started = std::chrono::steady_clock::now() < state.deadline;
                        DiagnosticLogLazy("batch-ip-round", [&]() {
                            return "batch_id=" + std::to_string(batch_id) + " ip_mode=round-robin round=" + std::to_string(round) +
                                   " device_index=" + std::to_string(result.device_index);
                        });
                        PollBatchDeviceIpOnce(device.session.get(), result, state);
                    }
                } catch (const std::exception& error) {
                    state.complete = true;
                    state.outcome.status = MapException(*device.session, error);
                    state.outcome.reason = error.what();
                } catch (...) {
                    state.complete = true;
                    state.outcome.status = OMNIBLE_STATUS_OPERATION_FAILED;
                    state.outcome.reason = "Unexpected exception while polling the device IP address.";
                }
                if (query_started) {
                    last_query_position = i;
                    last_query_finished_at = std::chrono::steady_clock::now();
                }
                if (state.complete) {
                    apply_ip_outcome(result, state.outcome);
                    result.ip_elapsed_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - ip_started_at).count());
                    finish_device(result, device.session, device.started, device.queue_position);
                    --pending;
                } else next_wake = std::min(next_wake, std::min(state.next_query, state.deadline));
            }
            if (pending != 0) std::this_thread::sleep_until(next_wake);
        }
    }
    DiagnosticLogLazy("batch", [&]() {
        return "batch_id=" + std::to_string(batch_id) + " stage=complete status=" +
               std::to_string(any_failure ? OMNIBLE_STATUS_OPERATION_FAILED : OMNIBLE_STATUS_OK) +
               " elapsed_ms=" + std::to_string(elapsed_ms());
    });
    if (out_results != nullptr) {
        std::copy(final_results.begin(), final_results.end(), out_results);
    }
    *out_result_count = selected.size();
    return any_failure ? OMNIBLE_STATUS_OPERATION_FAILED : OMNIBLE_STATUS_OK;
}

OmniBleStatus omnible_list_characteristics(OmniBleHandle handle, OmniBleCharacteristicInfo* items,
                                              size_t* item_count) {
    Session* session = AsSession(handle);
    if (session == nullptr || item_count == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        DiagnosticLogLazy("list-characteristics", [&]() {
            return std::string("enter items=") + (items != nullptr ? "provided" : "null") +
                   ", requested_count=" + std::to_string(*item_count) + ", state=" +
                   DescribePeripheralStateForLog(session->peripheral);
        });
        OmniBleStatus status = ValidateConnected(*session);
        if (status != OMNIBLE_STATUS_OK) {
            *item_count = 0;
            DiagnosticLogLazy("list-characteristics", [&]() {
                return "validate-failed status=" + std::to_string(static_cast<int>(status)) + ", state=" +
                       DescribePeripheralStateForLog(session->peripheral);
            });
            return status;
        }

        auto collected = CollectCharacteristics(session->peripheral);
        const size_t required = collected.size();
        DiagnosticLogLazy("list-characteristics", [&]() {
            return "collected required=" + std::to_string(required) + ", state=" +
                   DescribePeripheralStateForLog(session->peripheral);
        });

        if (items == nullptr) {
            *item_count = required;
            ClearError(*session);
            return OMNIBLE_STATUS_OK;
        }

        if (*item_count < required) {
            *item_count = required;
            SetError(*session, "The output array is too small for the available characteristics.");
            return OMNIBLE_STATUS_BUFFER_TOO_SMALL;
        }

        for (size_t index = 0; index < required; ++index) {
            items[index] = collected[index];
        }

        *item_count = required;
        DiagnosticLogLazy("list-characteristics", [&]() {
            return "success returned=" + std::to_string(required) + ", state=" +
                   DescribePeripheralStateForLog(session->peripheral);
        });
        ClearError(*session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        *item_count = 0;
        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_read(OmniBleHandle handle, const char* service_uuid, const char* characteristic_uuid,
                               uint8_t** data, size_t* data_size) {
    Session* session = AsSession(handle);
    if (session == nullptr || service_uuid == nullptr || characteristic_uuid == nullptr || data == nullptr ||
        data_size == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *data = nullptr;
    *data_size = 0;

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        OmniBleStatus status = ValidateConnected(*session);
        if (status != OMNIBLE_STATUS_OK) {
            return status;
        }

        const std::string service = TrimCopy(service_uuid);
        const std::string characteristic = TrimCopy(characteristic_uuid);
        if (service.empty() || characteristic.empty()) {
            SetError(*session, "The service UUID and characteristic UUID must not be empty.");
            return OMNIBLE_STATUS_INVALID_ARGUMENT;
        }


        (void)CachedSessionServices(*session, &service);
        const omnible::ble::Bytes payload = session->peripheral.read(service, characteristic);
        if (!CopyBufferToOutput(*session, payload.data(), payload.size(), data, data_size,
                                "Memory allocation failed while returning BLE read data.")) {
            return OMNIBLE_STATUS_OPERATION_FAILED;
        }

        ClearError(*session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        if (*data != nullptr) {
            std::free(*data);
            *data = nullptr;
        }
        *data_size = 0;

        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_write_request(OmniBleHandle handle, const char* service_uuid,
                                       const char* characteristic_uuid, const uint8_t* data, size_t data_size) {
    Session* session = AsSession(handle);
    if (session == nullptr || service_uuid == nullptr || characteristic_uuid == nullptr ||
        (data == nullptr && data_size != 0)) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        const std::string service = TrimCopy(service_uuid);
        const std::string characteristic = TrimCopy(characteristic_uuid);
        return WriteCharacteristic(*session, service, characteristic, data, data_size, true);
    } catch (const std::exception& ex) {

        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_write_command(OmniBleHandle handle, const char* service_uuid,
                                       const char* characteristic_uuid, const uint8_t* data, size_t data_size) {
    Session* session = AsSession(handle);
    if (session == nullptr || service_uuid == nullptr || characteristic_uuid == nullptr ||
        (data == nullptr && data_size != 0)) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        const std::string service = TrimCopy(service_uuid);
        const std::string characteristic = TrimCopy(characteristic_uuid);
        return WriteCharacteristic(*session, service, characteristic, data, data_size, false);
    } catch (const std::exception& ex) {

        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_protocol_configure_channel(OmniBleHandle handle,
                                                   const OmniBleProtocolChannelConfig* config) {
    Session* session = AsSession(handle);
    if (session == nullptr || config == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);

    const std::string service = TrimCopy(config->service_uuid);
    const std::string write_characteristic = TrimCopy(config->write_characteristic_uuid);
    const std::string read_characteristic = TrimCopy(config->read_characteristic_uuid);
    if (service.empty() || write_characteristic.empty() || read_characteristic.empty()) {
        SetError(*session, "Protocol channel UUIDs must not be empty.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::memset(&session->protocol_config, 0, sizeof(session->protocol_config));
    CopyStringToFixed(service, session->protocol_config.service_uuid);
    CopyStringToFixed(write_characteristic, session->protocol_config.write_characteristic_uuid);
    CopyStringToFixed(read_characteristic, session->protocol_config.read_characteristic_uuid);
    session->protocol_config.response_timeout_ms =
        config->response_timeout_ms != 0 ? config->response_timeout_ms : kDefaultProtocolResponseTimeoutMs;
    session->protocol_config.poll_interval_ms =
        config->poll_interval_ms != 0 ? config->poll_interval_ms : kDefaultProtocolPollIntervalMs;
    session->protocol_configured = true;
    ClearError(*session);
    return OMNIBLE_STATUS_OK;
}

OmniBleStatus omnible_protocol_transceive(OmniBleHandle handle, uint16_t opcode, const uint8_t* request_payload,
                                             size_t request_payload_size, uint8_t** response_payload,
                                             size_t* response_payload_size,
                                             OmniBleProtocolResponseInfo* response_info) {
    Session* session = AsSession(handle);
    if (session == nullptr || response_payload == nullptr || response_payload_size == nullptr ||
        (request_payload == nullptr && request_payload_size != 0)) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *response_payload = nullptr;
    *response_payload_size = 0;
    ClearProtocolResponseInfo(response_info);

    std::lock_guard<std::mutex> guard(session->mutex);

    OmniBleStatus status = ValidateConnected(*session);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    status = ValidateProtocolConfigured(*session);
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    if (request_payload_size > (std::numeric_limits<uint16_t>::max() - 10u)) {
        SetError(*session, "Protocol request payload is too large to fit in a single frame.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    const std::string service = session->protocol_config.service_uuid;
    const std::string write_characteristic = session->protocol_config.write_characteristic_uuid;
    const std::string read_characteristic = session->protocol_config.read_characteristic_uuid;
    const uint16_t request_id = AllocateProtocolRequestId(*session);
    const std::vector<uint8_t> request_frame =
        OmniBle::Protocol::BuildRequestFrame(opcode, request_id, request_payload, request_payload_size);

    status = WriteRequestUnlocked(*session, service, write_characteristic, request_frame.data(), request_frame.size());
    if (status != OMNIBLE_STATUS_OK) {
        return status;
    }

    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(session->protocol_config.response_timeout_ms);
    std::string last_decode_error;

    while (true) {
        uint8_t* raw_response = nullptr;
        size_t raw_response_size = 0;
        status = ReadCharacteristicUnlocked(*session, service, read_characteristic, &raw_response, &raw_response_size);
        if (status != OMNIBLE_STATUS_OK) {
            if (raw_response != nullptr) {
                std::free(raw_response);
            }
            return status;
        }

        if (raw_response_size != 0) {
            OmniBle::Protocol::DecodedResponse decoded;
            std::string decode_error;
            if (!OmniBle::Protocol::DecodeResponseFrame(raw_response, raw_response_size, &decoded, &decode_error)) {
                last_decode_error = std::move(decode_error);
            } else if (decoded.request_id == request_id && decoded.opcode == opcode) {
                FillProtocolResponseInfo(decoded, response_info);
                std::free(raw_response);
                raw_response = nullptr;

                if (decoded.error_code != 0) {
                    SetError(*session, FormatRemoteError(decoded.opcode, decoded.request_id, decoded.error_code));
                    return OMNIBLE_STATUS_REMOTE_ERROR;
                }

                if (!CopyBufferToOutput(*session, decoded.payload.data(), decoded.payload.size(), response_payload,
                                        response_payload_size,
                                        "Memory allocation failed while returning protocol response payload.")) {
                    return OMNIBLE_STATUS_OPERATION_FAILED;
                }

                ClearError(*session);
                return OMNIBLE_STATUS_OK;
            }
        }

        if (raw_response != nullptr) {
            std::free(raw_response);
        }

        if (std::chrono::steady_clock::now() >= deadline) {
            if (!last_decode_error.empty()) {
                SetError(*session, last_decode_error);
                return OMNIBLE_STATUS_PROTOCOL_ERROR;
            }

            SetError(*session, "Timed out while waiting for a matching protocol response.");
            return OMNIBLE_STATUS_TIMEOUT;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(session->protocol_config.poll_interval_ms));
    }
}

OmniBleStatus omnible_get_int_property(OmniBleHandle handle, uint32_t property_id, int32_t* value,
                                       OmniBleProtocolResponseInfo* response_info) {
    Session* session = AsSession(handle);
    if(session == nullptr || value == nullptr) return OMNIBLE_STATUS_INVALID_ARGUMENT;
    std::lock_guard<std::mutex> guard(session->mutex);
    uint8_t* payload = nullptr;
    size_t payload_size = 0;
    const OmniBleStatus status = ExecuteProperty(*session, libobsensor::omnible_property::kGetProperty,
                                                 property_id, nullptr, 0, &payload, &payload_size, response_info);
    if(status == OMNIBLE_STATUS_OK) {
        if(payload_size < sizeof(int32_t)) {
            SetError(*session, "Property response does not contain an integer value.");
            DiagnosticLogLazy("property-parse", [&]() {
                return "property=" + std::to_string(property_id) + ", response_bytes=" +
                       std::to_string(payload_size) + ", error=integer payload is too short";
            });
            std::free(payload);
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }
        *value = static_cast<int32_t>(libobsensor::omnible_property::readLe32(payload));
    }
    std::free(payload);
    return status;
}

OmniBleStatus omnible_set_int_property(OmniBleHandle handle, uint32_t property_id, int32_t value,
                                       OmniBleProtocolResponseInfo* response_info) {
    Session* session = AsSession(handle);
    if(session == nullptr) return OMNIBLE_STATUS_INVALID_ARGUMENT;
    uint8_t payload[sizeof(value)] = {};
    libobsensor::omnible_property::writeLe32(payload, static_cast<uint32_t>(value));
    std::lock_guard<std::mutex> guard(session->mutex);
    uint8_t* response = nullptr;
    size_t response_size = 0;
    const OmniBleStatus status = ExecuteProperty(*session, libobsensor::omnible_property::kSetProperty,
                                                 property_id, payload, sizeof(payload), &response,
                                                 &response_size, response_info);
    std::free(response);
    return status;
}

OmniBleStatus omnible_get_structured_data(OmniBleHandle handle, uint32_t property_id, uint8_t** data,
                                          size_t* data_size, OmniBleProtocolResponseInfo* response_info) {
    Session* session = AsSession(handle);
    if(session == nullptr || data == nullptr || data_size == nullptr) return OMNIBLE_STATUS_INVALID_ARGUMENT;
    std::lock_guard<std::mutex> guard(session->mutex);
    return ExecuteProperty(*session, libobsensor::omnible_property::kGetStructureData, property_id,
                            nullptr, 0, data, data_size, response_info);
}

OmniBleStatus omnible_set_structured_data(OmniBleHandle handle, uint32_t property_id, const uint8_t* data,
                                          size_t data_size, OmniBleProtocolResponseInfo* response_info) {
    Session* session = AsSession(handle);
    if(session == nullptr || (data == nullptr && data_size != 0) ||
       data_size > libobsensor::omnible_property::kMaxStructuredDataBytes) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> guard(session->mutex);
    uint8_t* response = nullptr;
    size_t response_size = 0;
    const OmniBleStatus status = ExecuteProperty(*session, libobsensor::omnible_property::kSetStructureData,
                                                 property_id, data, data_size, &response, &response_size,
                                                 response_info);
    std::free(response);
    return status;
}

OmniBleStatus omnible_start_recording(OmniBleHandle handle) {
    return omnible_set_int_property(handle, libobsensor::omnible_property::OmniBlePropertyService::kRecordingActionProperty, 1, nullptr);
}

OmniBleStatus omnible_stop_recording(OmniBleHandle handle) {
    return omnible_set_int_property(handle, libobsensor::omnible_property::OmniBlePropertyService::kRecordingActionProperty, 0, nullptr);
}

OmniBleStatus SetRecordingText(OmniBleHandle handle, uint32_t property_id, const char* text, bool directory) {
    Session* session = AsSession(handle);
    if(session == nullptr) return OMNIBLE_STATUS_INVALID_ARGUMENT;
    if(text == nullptr) {
        std::lock_guard<std::mutex> guard(session->mutex);
        const std::string error = directory ? "Recording directory must not be null."
                                            : "Recording file name must not be null.";
        SetError(*session, error);
        DiagnosticLogLazy("property-validation", [&]() {
            return "property=" + std::to_string(property_id) + ", error=" + error;
        });
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    std::vector<uint8_t> payload;
    std::string error;
    const bool valid = directory
                           ? libobsensor::omnible_property::OmniBlePropertyService::buildRecordingDirectoryPayload(
                                 text, &payload, &error)
                           : libobsensor::omnible_property::OmniBlePropertyService::buildRecordingFileNamePayload(
                                 text, &payload, &error);
    if(!valid) {
        std::lock_guard<std::mutex> guard(session->mutex);
        SetError(*session, error);
        DiagnosticLogLazy("property-validation", [&]() {
            return "property=" + std::to_string(property_id) + ", error=" + error;
        });
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    return omnible_set_structured_data(handle, property_id, payload.data(), payload.size(), nullptr);
}

OmniBleStatus omnible_set_recording_directory(OmniBleHandle handle, const char* directory) {
    return SetRecordingText(handle, libobsensor::omnible_property::OmniBlePropertyService::kRecordingDirectoryProperty, directory, true);
}

OmniBleStatus omnible_set_recording_file_name(OmniBleHandle handle, const char* file_name) {
    return SetRecordingText(handle, libobsensor::omnible_property::OmniBlePropertyService::kRecordingFileNameProperty, file_name, false);
}

OmniBleStatus omnible_set_wifi_config(OmniBleHandle handle, const char* ssid, const char* password,
                                        OmniBleProtocolResponseInfo* response_info) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::string error_message;
    std::vector<uint8_t> payload = BuildProtocolWifiConfigPayload(ssid, password, &error_message);
    if (payload.empty() && !error_message.empty()) {
        std::lock_guard<std::mutex> guard(session->mutex);
        SetError(*session, error_message);
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    uint8_t* response_payload = nullptr;
    size_t response_payload_size = 0;
    const OmniBleStatus status = omnible_protocol_transceive(
        handle, OMNIBLE_PROTOCOL_OPCODE_SET_WIFI_CONFIG, payload.data(), payload.size(), &response_payload,
        &response_payload_size, response_info);
    omnible_free_memory(response_payload);
    (void)response_payload_size;
    return status;
}

OmniBleStatus omnible_get_ip_address(OmniBleHandle handle, char* buffer, size_t buffer_size, size_t* required_size,
                                       OmniBleProtocolResponseInfo* response_info) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    uint8_t* response_payload = nullptr;
    size_t response_payload_size = 0;
    const OmniBleStatus status = omnible_protocol_transceive(
        handle, OMNIBLE_PROTOCOL_OPCODE_GET_IP_ADDRESS, nullptr, 0, &response_payload, &response_payload_size,
        response_info);
    if (status != OMNIBLE_STATUS_OK) {
        omnible_free_memory(response_payload);
        if (required_size != nullptr) {
            *required_size = 0;
        }
        return status;
    }

    size_t text_length = response_payload_size;
    while (text_length > 0 && response_payload[text_length - 1] == '\0') {
        --text_length;
    }

    const size_t needed = text_length + 1;
    if (required_size != nullptr) {
        *required_size = needed;
    }

    if (buffer == nullptr) {
        omnible_free_memory(response_payload);
        return OMNIBLE_STATUS_OK;
    }

    if (buffer_size < needed) {
        omnible_free_memory(response_payload);
        std::lock_guard<std::mutex> guard(session->mutex);
        SetError(*session, "The output buffer is too small for the IP address.");
        return OMNIBLE_STATUS_BUFFER_TOO_SMALL;
    }

    if (text_length > 0) {
        std::memcpy(buffer, response_payload, text_length);
    }
    buffer[text_length] = '\0';
    omnible_free_memory(response_payload);

    std::lock_guard<std::mutex> guard(session->mutex);
    ClearError(*session);
    return OMNIBLE_STATUS_OK;
}

OmniBleStatus omnible_wait_for_notification(OmniBleHandle handle, const char* notify_service_uuid,
                                              const char* notify_characteristic_uuid, int timeout_ms,
                                              uint8_t** notify_data, size_t* notify_data_size) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        OmniBleStatus status = WaitForNotificationImpl(*session, notify_service_uuid, notify_characteristic_uuid,
                                                         timeout_ms, notify_data, notify_data_size);        return status;
    } catch (const std::exception& ex) {
        if (notify_data != nullptr) {
            *notify_data = nullptr;
        }
        if (notify_data_size != nullptr) {
            *notify_data_size = 0;
        }        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_write_request_and_wait_for_notification(
    OmniBleHandle handle, const char* write_service_uuid, const char* write_characteristic_uuid,
    const uint8_t* write_data, size_t write_data_size, const char* notify_service_uuid,
    const char* notify_characteristic_uuid, int timeout_ms, uint8_t** notify_data, size_t* notify_data_size) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        OmniBleStatus status = WriteAndWaitForNotificationImpl(
            *session, write_service_uuid, write_characteristic_uuid, write_data, write_data_size, notify_service_uuid,
            notify_characteristic_uuid, timeout_ms, notify_data, notify_data_size, true,
            [&session, write_data, write_data_size](const std::string& service, const std::string& characteristic) {
                session->peripheral.write_request(service, characteristic, MakeByteArray(write_data, write_data_size));
            });
        return status;
    } catch (const std::exception& ex) {
        if (notify_data != nullptr) {
            *notify_data = nullptr;
        }
        if (notify_data_size != nullptr) {
            *notify_data_size = 0;
        }        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_write_command_and_wait_for_notification(
    OmniBleHandle handle, const char* write_service_uuid, const char* write_characteristic_uuid,
    const uint8_t* write_data, size_t write_data_size, const char* notify_service_uuid,
    const char* notify_characteristic_uuid, int timeout_ms, uint8_t** notify_data, size_t* notify_data_size) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        OmniBleStatus status = WriteAndWaitForNotificationImpl(
            *session, write_service_uuid, write_characteristic_uuid, write_data, write_data_size, notify_service_uuid,
            notify_characteristic_uuid, timeout_ms, notify_data, notify_data_size, false,
            [&session, write_data, write_data_size](const std::string& service, const std::string& characteristic) {
                session->peripheral.write_command(service, characteristic, MakeByteArray(write_data, write_data_size));
            });
        return status;
    } catch (const std::exception& ex) {
        if (notify_data != nullptr) {
            *notify_data = nullptr;
        }
        if (notify_data_size != nullptr) {
            *notify_data_size = 0;
        }
        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_write_request_and_poll_read(
    OmniBleHandle handle, const char* write_service_uuid, const char* write_characteristic_uuid,
    const uint8_t* write_data, size_t write_data_size, const char* read_service_uuid,
    const char* read_characteristic_uuid, int timeout_ms, uint8_t** read_data, size_t* read_data_size) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        return WriteRequestAndPollReadImpl(*session, write_service_uuid, write_characteristic_uuid, write_data,
                                           write_data_size, read_service_uuid, read_characteristic_uuid, timeout_ms,
                                           read_data, read_data_size);
    } catch (const std::exception& ex) {
        if (read_data != nullptr) {
            std::free(*read_data);
            *read_data = nullptr;
        }
        if (read_data_size != nullptr) {
            *read_data_size = 0;
        }
        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_configure_wifi(
    OmniBleHandle handle, const char* ssid, const char* password, int timeout_ms,
    OmniBleWifiConfigResponse* response) {
    Session* session = AsSession(handle);
    if (session == nullptr || ssid == nullptr || password == nullptr || response == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    ClearWifiConfigResponse(response);

    const std::string ssid_text(ssid);
    const std::string password_text(password);

    uint8_t* raw_response = nullptr;
    size_t raw_response_size = 0;
    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        if (ssid_text.empty()) {
            SetError(*session, "Wi-Fi SSID must not be empty.");
            return OMNIBLE_STATUS_INVALID_ARGUMENT;
        }
        if (ssid_text.size() > OMNIBLE_WIFI_SSID_FIELD_LENGTH) {
            SetError(*session, "Wi-Fi SSID exceeds the 32-byte protocol field length.");
            return OMNIBLE_STATUS_INVALID_ARGUMENT;
        }
        if (password_text.size() > OMNIBLE_WIFI_PASSWORD_FIELD_LENGTH) {
            SetError(*session, "Wi-Fi password exceeds the 32-byte protocol field length.");
            return OMNIBLE_STATUS_INVALID_ARGUMENT;
        }

        std::vector<uint8_t> request(kWifiConfigRequestLength, 0);
        std::memcpy(request.data(), kWifiConfigCommandId, kProtocolCommandIdLength);
        if (!CopyTextToProtocolField(ssid_text, request.data() + kProtocolCommandIdLength,
                                     OMNIBLE_WIFI_SSID_FIELD_LENGTH) ||
            !CopyTextToProtocolField(password_text,
                                     request.data() + kProtocolCommandIdLength + OMNIBLE_WIFI_SSID_FIELD_LENGTH,
                                     OMNIBLE_WIFI_PASSWORD_FIELD_LENGTH)) {
            SetError(*session, "Failed to encode the Wi-Fi provisioning request payload.");
            return OMNIBLE_STATUS_INVALID_ARGUMENT;
        }

        OmniBleStatus status =
            WriteRequestAndPollReadImpl(*session, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid,
                                        request.data(), request.size(), kFixedProtocolServiceUuid,
                                        kFixedProtocolCharacteristicUuid, timeout_ms, &raw_response,
                                        &raw_response_size);
        if (status != OMNIBLE_STATUS_OK) {
            return status;
        }

        TraceProtocolResponse(*session, kWifiConfigCommandId, raw_response, raw_response_size);
        const std::string actual_command_id = DescribeProtocolCommandId(raw_response, raw_response_size);
        if (!HasExpectedProtocolCommandId(raw_response, raw_response_size, kWifiConfigCommandId)) {
            std::free(raw_response);
            raw_response = nullptr;
            SetError(*session, "A001 mismatch: expected A001, got " + actual_command_id + " (" +
                                   std::to_string(raw_response_size) + " bytes).");
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }
        if (raw_response_size != kWifiConfigResponseLength) {
            std::free(raw_response);
            raw_response = nullptr;
            SetError(*session, "A001 length invalid: expected " + std::to_string(kWifiConfigResponseLength) +
                                   ", got " + std::to_string(raw_response_size) + " bytes.");
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }

        const uint8_t result = raw_response[kProtocolCommandIdLength];
        if (result != static_cast<uint8_t>('0') && result != static_cast<uint8_t>('1')) {
            std::free(raw_response);
            raw_response = nullptr;
            SetError(*session, "A001 result invalid: expected 0 or 1, got " +
                                   std::string(1, static_cast<char>(result)) + '.');
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }

        response->result = static_cast<uint8_t>(result - static_cast<uint8_t>('0'));
        CopyStringToFixed(
            ParseProtocolTextField(raw_response + kProtocolCommandIdLength + 1, OMNIBLE_WIFI_REASON_FIELD_LENGTH),
            response->reason);
        std::free(raw_response);
        raw_response = nullptr;
        ClearError(*session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        if (raw_response != nullptr) {
            std::free(raw_response);
        }
        ClearWifiConfigResponse(response);
        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_request_ip(
    OmniBleHandle handle, int timeout_ms, OmniBleIpResponse* response) {
    Session* session = AsSession(handle);
    if (session == nullptr || response == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    ClearIpResponse(response);

    uint8_t request[kRequestIpRequestLength] = {};
    std::memcpy(request, kRequestIpCommandId, kProtocolCommandIdLength);

    uint8_t* raw_response = nullptr;
    size_t raw_response_size = 0;
    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        session->ip_frame_kind = IpFrameKind::None;
        session->stale_wifi_response = {};
        ++session->diagnostic_ip_query;
        OmniBleStatus status =
            WriteRequestAndPollReadImpl(*session, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid, request,
                                        sizeof(request), kFixedProtocolServiceUuid,
                                        kFixedProtocolCharacteristicUuid, timeout_ms, &raw_response,
                                        &raw_response_size);
        if (status != OMNIBLE_STATUS_OK) {
            return status;
        }

        TraceProtocolResponse(*session, kRequestIpCommandId, raw_response, raw_response_size);

        session->ip_frame_kind = IpFrameKind::Malformed;
        // A001/A002 have no request ID: preserve a delayed A001 failure, and let
        // batch polling confirm it with a bounded number of fresh A002 requests.
        if (HasExpectedProtocolCommandId(raw_response, raw_response_size, kWifiConfigCommandId) &&
            raw_response_size == kWifiConfigResponseLength &&
            (raw_response[4] == '0' || raw_response[4] == '1')) {
            session->stale_wifi_response.result = static_cast<uint8_t>(raw_response[4] - '0');
            CopyStringToFixed(ParseProtocolTextField(raw_response + 5, OMNIBLE_WIFI_REASON_FIELD_LENGTH),
                              session->stale_wifi_response.reason);
            session->ip_frame_kind = raw_response[4] == '0' ? IpFrameKind::StaleAccepted : IpFrameKind::StaleFailure;
            SetError(*session, std::string("A002 received an unattributed A001 response: result=") +
                     std::to_string(session->stale_wifi_response.result) + " reason=" + session->stale_wifi_response.reason);
            std::free(raw_response);
            raw_response = nullptr;
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }
        const std::string actual_command_id = DescribeProtocolCommandId(raw_response, raw_response_size);
        if (!HasExpectedProtocolCommandId(raw_response, raw_response_size, kRequestIpCommandId)) {
            std::free(raw_response);
            raw_response = nullptr;
            SetError(*session, "A002 mismatch: expected A002, got " + actual_command_id + " (" +
                                   std::to_string(raw_response_size) + " bytes).");
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }
        if (raw_response_size != kRequestIpResponseLength) {
            std::free(raw_response);
            raw_response = nullptr;
            SetError(*session, "A002 length invalid: expected " + std::to_string(kRequestIpResponseLength) +
                                   ", got " + std::to_string(raw_response_size) + " bytes.");
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }

        const uint8_t result = raw_response[kProtocolCommandIdLength];
        if (result < static_cast<uint8_t>('0') || result > static_cast<uint8_t>('3')) {
            std::free(raw_response);
            raw_response = nullptr;
            SetError(*session, "A002 result invalid: expected 0-3, got " +
                                   std::string(1, static_cast<char>(result)) + '.');
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }

        response->result = static_cast<uint8_t>(result - static_cast<uint8_t>('0'));
        const std::string text =
            ParseProtocolTextField(raw_response + kProtocolCommandIdLength + 1, OMNIBLE_IP_FIELD_LENGTH);
        if (response->result == OMNIBLE_IP_RESULT_SUCCESS) {
            CopyStringToFixed(text, response->ip);
        } else {
            CopyStringToFixed(text, response->reason);
        }
        if (response->result == OMNIBLE_IP_RESULT_SUCCESS && response->ip[0] == '\0') {
            std::free(raw_response);
            raw_response = nullptr;
            SetError(*session, "A002 reported success with an empty IP address.");
            return OMNIBLE_STATUS_PROTOCOL_ERROR;
        }
        session->ip_frame_kind = IpFrameKind::Ip;
        std::free(raw_response);
        raw_response = nullptr;
        ClearError(*session);
        return OMNIBLE_STATUS_OK;
    } catch (const std::exception& ex) {
        if (raw_response != nullptr) {
            std::free(raw_response);
        }
        ClearIpResponse(response);
        return MapException(*session, ex);
    }
}

OmniBleStatus omnible_scan_wifi(
    OmniBleHandle handle, const char* ssid_prefix, uint16_t scan_time_seconds, uint16_t fragment_size,
    int timeout_ms, OmniBleWifiScanResult** results,
    size_t* result_count, uint8_t* device_status_code) {
    if (results == nullptr || result_count == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    *results = nullptr;
    *result_count = 0;
    if (device_status_code != nullptr) {
        *device_status_code = 0;
    }

    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    if (scan_time_seconds < 1 || scan_time_seconds > 60) {
        std::lock_guard<std::mutex> guard(session->mutex);
        SetError(*session, "The Wi-Fi scan time must be between 1 and 60 seconds.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    if (fragment_size < 8 || fragment_size > 509) {
        std::lock_guard<std::mutex> guard(session->mutex);
        SetError(*session, "The Wi-Fi scan fragment size must be between 8 and 509 bytes.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    const std::string prefix = ssid_prefix != nullptr ? std::string(ssid_prefix) : std::string();
    if (prefix.size() > OMNIBLE_A003_PREFIX_FIELD_LENGTH) {
        std::lock_guard<std::mutex> guard(session->mutex);
        SetError(*session, "The SSID prefix exceeds the 16-byte protocol field length.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }
    if (!IsValidUtf8(reinterpret_cast<const uint8_t*>(prefix.data()), prefix.size())) {
        std::lock_guard<std::mutex> guard(session->mutex);
        SetError(*session, "The SSID prefix must be valid UTF-8.");
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::vector<uint8_t> request(OMNIBLE_A003_REQUEST_LENGTH, 0);
    std::memcpy(request.data(), kWifiScanCommandId, kProtocolCommandIdLength);
    request[4] = static_cast<uint8_t>(scan_time_seconds & 0xffu);
    request[5] = static_cast<uint8_t>((scan_time_seconds >> 8u) & 0xffu);
    request[6] = static_cast<uint8_t>(fragment_size & 0xffu);
    request[7] = static_cast<uint8_t>((fragment_size >> 8u) & 0xffu);
    if (!prefix.empty()) {
        std::memcpy(request.data() + kProtocolCommandIdLength + 4, prefix.data(), prefix.size());
    }

    std::vector<std::vector<uint8_t>> frames;
    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        const int effective_timeout = timeout_ms > 0 ? timeout_ms :
                                                        (static_cast<int>(scan_time_seconds) + 10) * 1000;
        OmniBleStatus status = WriteAndCollectWifiNotificationsImpl(
            *session, kFixedProtocolServiceUuid, kFixedProtocolCharacteristicUuid, request.data(), request.size(),
            kFixedProtocolServiceUuid, kA003NotifyCharacteristicUuid, effective_timeout, &frames,
            [&session, &request](const std::string& service, const std::string& characteristic) {
                session->peripheral.write_request(service, characteristic, MakeByteArray(request.data(), request.size()));
            });
        if (status != OMNIBLE_STATUS_OK) {
            return status;
        }

        return ParseWifiScanResponse(*session, frames, results, result_count, device_status_code);
    } catch (const std::exception& ex) {
        if (*results != nullptr) {
            std::free(*results);
            *results = nullptr;
        }
        *result_count = 0;
        return MapExceptionWithContext(*session, ex, "Wi-Fi scan failed: ");
    }
}

OmniBleStatus omnible_sync_wrist_bluetooth_names(
    OmniBleHandle handle, const char* const* device_names, size_t device_count) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::string error_message;
    std::vector<uint8_t> request =
        BuildA004WristBluetoothSyncPayload(device_names, device_count, &error_message);
    if (request.empty()) {
        std::lock_guard<std::mutex> guard(session->mutex);
        SetError(*session, error_message.empty() ? "Failed to build the wrist sync request payload." : error_message);
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    try {
        OmniBleStatus status = ValidateConnected(*session);
        if (status != OMNIBLE_STATUS_OK) {
            return status;
        }

        const uint16_t mtu = QueryCurrentMtu(*session);
        const uint16_t required_mtu = static_cast<uint16_t>(request.size() + 3);
        if (mtu != 0 && mtu < required_mtu) {
            SetError(*session,
                     "Wrist Bluetooth sync requires negotiated ATT MTU >= " + std::to_string(required_mtu) +
                         " bytes for the current payload (" + std::to_string(request.size()) +
                         " bytes). Current MTU is " + std::to_string(mtu) + '.');
            return OMNIBLE_STATUS_OPERATION_FAILED;
        }

        return WriteCharacteristic(*session, kFixedProtocolServiceUuid, kA004CharacteristicUuid, request.data(),
                                   request.size(), true);
    } catch (const std::exception& ex) {
        return MapExceptionWithContext(*session, ex, "Wrist Bluetooth sync failed: ");
    }
}

void omnible_free_memory(void* memory) {
    std::free(memory);
}

OmniBleStatus omnible_get_last_error(OmniBleHandle handle, char* buffer, size_t buffer_size,
                                       size_t* required_size) {
    Session* session = AsSession(handle);
    if (session == nullptr) {
        return OMNIBLE_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> guard(session->mutex);
    const size_t required = session->last_error.size() + 1;
    if (required_size != nullptr) {
        *required_size = required;
    }

    if (buffer == nullptr) {
        return OMNIBLE_STATUS_OK;
    }

    if (buffer_size < required) {
        return OMNIBLE_STATUS_BUFFER_TOO_SMALL;
    }

    CopyStringToBuffer(session->last_error, buffer, buffer_size);
    return OMNIBLE_STATUS_OK;
}

void omnible_enable_diagnostics(const char* log_file_path, int enable_trace) {
    // The switches live in owned state, not in the process environment. Writing
    // _putenv_s/setenv here raced with concurrent getenv() calls on logging
    // threads, and the environment is process-global, so toggling diagnostics
    // leaked into unrelated libraries and child processes.
    SetDiagnosticLogFilePath(log_file_path != nullptr ? std::string(log_file_path) : DefaultDiagnosticLogPath());
    const bool trace = enable_trace != 0;
    SetTraceLoggingEnabled(trace);
    SetDiagnosticLoggingEnabled(trace);
    if (trace) {
        ConfigureOmniBleDiagnosticLogging();
    }
}

}  // extern "C"
