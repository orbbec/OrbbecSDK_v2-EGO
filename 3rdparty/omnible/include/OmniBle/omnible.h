#ifndef OMNIBLE_OMNIBLE_H_
#define OMNIBLE_OMNIBLE_H_

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#if defined(OMNIBLE_STATIC)
#define OMNIBLE_API
#elif defined(OMNIBLE_BUILDING_DLL)
#define OMNIBLE_API __declspec(dllexport)
#else
#define OMNIBLE_API __declspec(dllimport)
#endif
#else
#if defined(OMNIBLE_STATIC)
#define OMNIBLE_API
#else
#define OMNIBLE_API __attribute__((visibility("default")))
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque handle for one OmniBle session instance. */
typedef void* OmniBleHandle;

/* Opaque, immutable collection of peripherals discovered by one BLE scan. */
typedef void* OmniBleScanSnapshot;

/* Return codes for all OmniBle C API calls. */
typedef enum OmniBleStatus {
    OMNIBLE_STATUS_OK = 0,
    OMNIBLE_STATUS_INVALID_ARGUMENT = 1,
    OMNIBLE_STATUS_ADAPTER_NOT_FOUND = 2,
    OMNIBLE_STATUS_DEVICE_NOT_FOUND = 3,
    OMNIBLE_STATUS_NOT_CONNECTED = 4,
    OMNIBLE_STATUS_BUFFER_TOO_SMALL = 5,
    OMNIBLE_STATUS_BLUETOOTH_UNAVAILABLE = 6,
    OMNIBLE_STATUS_OPERATION_FAILED = 7,
    OMNIBLE_STATUS_TIMEOUT = 8,
    OMNIBLE_STATUS_PROTOCOL_ERROR = 9,
    OMNIBLE_STATUS_REMOTE_ERROR = 10,
    OMNIBLE_STATUS_NOT_CONFIGURED = 11
} OmniBleStatus;

#define OMNIBLE_UUID_MAX_LENGTH 40
#define OMNIBLE_DEVICE_NAME_MAX_LENGTH 256
#define OMNIBLE_DEVICE_ADDRESS_MAX_LENGTH 64
#define OMNIBLE_WIFI_SSID_FIELD_LENGTH 32
#define OMNIBLE_WIFI_PASSWORD_FIELD_LENGTH 32
#define OMNIBLE_WIFI_REASON_FIELD_LENGTH 64
#define OMNIBLE_REASON_FIELD_LENGTH 256
#define OMNIBLE_IP_FIELD_LENGTH 32
#define OMNIBLE_A003_PREFIX_FIELD_LENGTH 16
#define OMNIBLE_A003_REQUEST_LENGTH 24
#define OMNIBLE_A003_DEFAULT_SCAN_TIME_SECONDS 2
#define OMNIBLE_A003_FRAGMENT_SIZE 64
#define OMNIBLE_A003_MAX_SSID_LENGTH 32
#define OMNIBLE_A004_MAX_DEVICE_COUNT 11
#define OMNIBLE_A004_MAX_SLAVE_DEVICE_COUNT 10
#define OMNIBLE_A004_DEVICE_NAME_MAX_LENGTH 32
/* Largest A004 frame: 7-byte header + count + 11 x (length byte + 32 bytes).
 * Including the 3-byte ATT overhead, the required MTU is 374. */
#define OMNIBLE_A004_REQUIRED_MTU 374

/*
 * Fixed buffer sizes used by the public structs below.
 * All string buffers include the trailing NUL terminator.
 */

/* Characteristic capability information returned by OmniBle_ListCharacteristics(). */
typedef struct OmniBleCharacteristicInfo {
    /* Service UUID that owns the characteristic. */
    char service_uuid[OMNIBLE_UUID_MAX_LENGTH];
    /* Characteristic UUID inside the service. */
    char characteristic_uuid[OMNIBLE_UUID_MAX_LENGTH];
    /* Non-zero when the characteristic supports read. */
    uint8_t can_read;
    /* Non-zero when ATT Write Request is supported. */
    uint8_t can_write_request;
    /* Non-zero when ATT Write Command is supported. */
    uint8_t can_write_command;
    /* Non-zero when notifications are supported. */
    uint8_t can_notify;
    /* Non-zero when indications are supported. */
    uint8_t can_indicate;
} OmniBleCharacteristicInfo;

/* Device information returned by OmniBle_ScanDevices(). */
typedef struct OmniBleDeviceInfo {
    /* Advertised device name, or empty when unavailable. */
    char device_name[OMNIBLE_DEVICE_NAME_MAX_LENGTH];
    /* Device MAC address or platform address string. */
    char device_address[OMNIBLE_DEVICE_ADDRESS_MAX_LENGTH];
    /* RSSI captured during the scan. */
    int16_t rssi;
    /* Non-zero when the device is reported as connectable. */
    uint8_t is_connectable;
} OmniBleDeviceInfo;

/* Realtime scan event type reported by OmniBle_ScanDevicesRealtime(). */
typedef enum OmniBleScanEventType {
    OMNIBLE_SCAN_EVENT_FOUND = 0,
    OMNIBLE_SCAN_EVENT_UPDATED = 1
} OmniBleScanEventType;

/* Callback invoked as scan results arrive during OmniBle_ScanDevicesRealtime(). */
typedef void (*OmniBleScanResultCallback)(
    const OmniBleDeviceInfo* device,
    OmniBleScanEventType event_type,
    void* user_data);

/* Lifecycle state reported by OmniBle_ProvisionWifiBatch(). */
typedef enum OmniBleBatchProvisionState {
    OMNIBLE_BATCH_PROVISION_QUEUED = 0,
    OMNIBLE_BATCH_PROVISION_CONNECTING = 1,
    OMNIBLE_BATCH_PROVISION_PROVISIONING = 2,
    OMNIBLE_BATCH_PROVISION_SUCCEEDED = 3,
    OMNIBLE_BATCH_PROVISION_FAILED = 4,
    OMNIBLE_BATCH_PROVISION_REQUESTING_IP = 5
} OmniBleBatchProvisionState;

/* Inputs for the synchronous, bounded-concurrency Wi-Fi provisioning batch. */
typedef struct OmniBleBatchProvisionRequest {
    /* Indices of the snapshot devices to provision. Each index must appear at
     * most once and must be below the snapshot's device count. */
    const size_t* device_indices;
    /* Number of entries in device_indices. */
    size_t device_count;
    /* Wi-Fi network to configure on every selected device. */
    const char* ssid;
    const char* password;
    /* Maximum simultaneous GATT connections during the batch. A value of 0
     * keeps the library default (5 on all platforms except Linux which is 1).
     * Values exceeding the platform default are clamped to the default. Lower
     * values trade throughput for reliability/probing. */
    size_t connection_limit;
} OmniBleBatchProvisionRequest;

/*
 * Per-device progress and terminal result reported by a Wi-Fi provisioning
 * batch, both through the optional callback and through the out_results array.
 */
typedef struct OmniBleBatchProvisionResult {
    /* Index into the scan snapshot passed to OmniBle_ProvisionWifiBatch(). */
    size_t device_index;
    /* Device information captured at batch start from the refreshed snapshot. */
    OmniBleDeviceInfo device;
    OmniBleBatchProvisionState state;
    /* Terminal operation status. It is OK while the device is still pending. */
    OmniBleStatus status;
    /* Device-defined result from the A001 response, when one was received. */
    uint8_t wifi_result;
    /* Library or device failure reason. Empty while the operation is pending. */
    char reason[OMNIBLE_REASON_FIELD_LENGTH + 1];
    /* Time spent waiting for a worker slot, then per-device operation durations. */
    uint64_t queue_elapsed_ms;
    uint64_t connect_elapsed_ms;
    uint64_t configure_elapsed_ms;
    uint64_t total_elapsed_ms;
    /* Device-defined result from the final A002 response, when one was received. */
    uint8_t ip_result;
    /* IP address returned by A002 when provisioning completes successfully. */
    char ip[OMNIBLE_IP_FIELD_LENGTH + 1];
    /* Time in the batch IP phase, including any remaining initial settle delay. */
    uint64_t ip_elapsed_ms;
} OmniBleBatchProvisionResult;

/*
 * Optional progress notification for a Wi-Fi provisioning batch. Invoked for
 * every state transition of every selected device. Callbacks may run
 * concurrently on batch worker threads and must return promptly. Passing NULL
 * skips the notifications; per-device final results are still available
 * through out_results. When the batch also fills out_results, the terminal
 * SUCCEEDED/FAILED callback always precedes the call's return.
 */
typedef void (*OmniBleBatchProvisionCallback)(
    const OmniBleBatchProvisionResult* result,
    void* user_data);

/* Application-layer protocol opcodes described by the BLE protocol document. */
typedef enum OmniBleProtocolOpcode {
    OMNIBLE_PROTOCOL_OPCODE_SET_WIFI_CONFIG = 0x0001,
    OMNIBLE_PROTOCOL_OPCODE_GET_IP_ADDRESS = 0x0002
} OmniBleProtocolOpcode;

/* Protocol channel selection for document-defined request/response traffic. */
typedef struct OmniBleProtocolChannelConfig {
    /* Service UUID that owns the protocol characteristics. */
    char service_uuid[OMNIBLE_UUID_MAX_LENGTH];
    /* Characteristic UUID used for request writes. */
    char write_characteristic_uuid[OMNIBLE_UUID_MAX_LENGTH];
    /* Characteristic UUID used for response reads. */
    char read_characteristic_uuid[OMNIBLE_UUID_MAX_LENGTH];
    /* Total time to wait for a matching response. 0 uses the library default. */
    uint32_t response_timeout_ms;
    /* Delay between response polls. 0 uses the library default. */
    uint32_t poll_interval_ms;
} OmniBleProtocolChannelConfig;

/* Metadata returned by protocol-layer operations. */
typedef struct OmniBleProtocolResponseInfo {
    /* Response opcode echoed by the device. */
    uint16_t opcode;
    /* Response request identifier echoed by the device. */
    uint16_t request_id;
    /* Device-defined status code from the protocol response. */
    uint16_t device_error_code;
} OmniBleProtocolResponseInfo;

/* Wi-Fi provisioning response returned by OmniBle_ConfigureWifi(). */
typedef struct OmniBleWifiConfigResponse {
    /* 0 means success, 1 means failure. */
    uint8_t result;
    /* Failure reason text, or the success message returned by the device. */
    char reason[OMNIBLE_WIFI_REASON_FIELD_LENGTH + 1];
} OmniBleWifiConfigResponse;

/* Device result codes returned by OmniBle_RequestIp(). */
typedef enum OmniBleIpResult {
    OMNIBLE_IP_RESULT_SUCCESS = 0,
    OMNIBLE_IP_RESULT_NOT_CONFIGURED = 1,
    OMNIBLE_IP_RESULT_CONFIGURING = 2,
    OMNIBLE_IP_RESULT_CONFIGURE_FAILED = 3
} OmniBleIpResult;

/* IP query response returned by OmniBle_RequestIp(). */
typedef struct OmniBleIpResponse {
    /* One of the OmniBleIpResult values. */
    uint8_t result;
    /* IPv4 or other device-reported IP text when result is success. */
    char ip[OMNIBLE_IP_FIELD_LENGTH + 1];
    /* Failure or status text when result is not success. */
    char reason[OMNIBLE_IP_FIELD_LENGTH + 1];
} OmniBleIpResponse;

/* One SSID returned by the A003 Wi-Fi scan command. */
typedef struct OmniBleWifiScanResult {
    /* UTF-8 SSID, NUL terminated. The protocol value is limited to 32 bytes. */
    char ssid[OMNIBLE_A003_MAX_SSID_LENGTH + 1];
} OmniBleWifiScanResult;

/*
 * Initializes the Android JVM bridge used by the BLE backend.
 * Call this once from JNI_OnLoad() before using any other OmniBle API on Android.
 */
#if defined(__ANDROID__)
OMNIBLE_API OmniBleStatus OmniBle_Android_InitializeJavaVM(void* java_vm);
#endif

/*
 * Creates a new BLE session handle.
 * out_handle must not be NULL. Destroy the returned handle with OmniBle_Destroy().
 */
OMNIBLE_API OmniBleStatus OmniBle_Create(OmniBleHandle* out_handle);

/* Destroys a session handle. Passing NULL is allowed. */
OMNIBLE_API void OmniBle_Destroy(OmniBleHandle handle);

/*
 * Scans and connects to the strongest connectable device whose name matches device_name.
 * scan_timeout_ms <= 0 uses the library default scan timeout.
 * Any existing connection on the same handle is closed first.
 */
OMNIBLE_API OmniBleStatus OmniBle_ConnectByName(
    OmniBleHandle handle, const char* device_name, int scan_timeout_ms);

/*
 * Scans and connects to the strongest connectable device whose address matches device_address.
 * scan_timeout_ms <= 0 uses the library default scan timeout.
 * Any existing connection on the same handle is closed first.
 */
OMNIBLE_API OmniBleStatus OmniBle_ConnectByAddress(
    OmniBleHandle handle, const char* device_address, int scan_timeout_ms);

/* Disconnects the current peripheral if one is connected. */
OMNIBLE_API OmniBleStatus OmniBle_Disconnect(OmniBleHandle handle);

/* Writes 1 to connected when a peripheral is connected, otherwise writes 0. */
OMNIBLE_API OmniBleStatus OmniBle_IsConnected(OmniBleHandle handle, int* connected);

/* Returns the negotiated MTU of the current connection. */
OMNIBLE_API OmniBleStatus OmniBle_GetMtu(OmniBleHandle handle, uint16_t* mtu);

/*
 * Scans for nearby BLE devices.
 * Use a two-pass call pattern:
 *   1. pass items == NULL to query the required item_count
 *   2. allocate an array and call again to receive the results
 * Returns OMNIBLE_STATUS_BUFFER_TOO_SMALL when the provided array is too small.
 */
OMNIBLE_API OmniBleStatus OmniBle_ScanDevices(
    OmniBleHandle handle, int scan_timeout_ms, OmniBleDeviceInfo* items, size_t* item_count);

/*
 * Scans for nearby BLE devices and reports matching results in real time through callback.
 * The callback may be invoked from a backend-managed worker thread and must return quickly.
 * Do not call OmniBle APIs with the same handle from inside the callback.
 * When out_items is not NULL, the library allocates the final deduplicated result array and the caller
 * must release it with OmniBle_FreeMemory().
 */
OMNIBLE_API OmniBleStatus OmniBle_ScanDevicesRealtime(
    OmniBleHandle handle,
    int scan_timeout_ms,
    OmniBleScanResultCallback callback,
    void* user_data,
    OmniBleDeviceInfo** out_items,
    size_t* out_item_count);

/*
 * Performs one scan and retains the platform-native peripheral objects for
 * direct use by independent connection sessions. Destroy the snapshot after all
 * sessions and batch operations that use it have completed.
 */
OMNIBLE_API OmniBleStatus OmniBle_CreateScanSnapshot(
    int scan_timeout_ms,
    OmniBleScanSnapshot* out_snapshot);

/*
 * Returns devices in a scan snapshot using the same two-pass convention as
 * OmniBle_ScanDevices(). The device index is stable for the snapshot lifetime.
 */
OMNIBLE_API OmniBleStatus OmniBle_GetScanSnapshotDevices(
    OmniBleScanSnapshot snapshot,
    OmniBleDeviceInfo* items,
    size_t* item_count);

/*
 * Rescans and merges entries by Bluetooth address, preserving snapshot indices.
 * Found, unleased entries are refreshed; missing entries are retained for direct
 * connection and recorded as stale. Leased entries are never replaced.
 * Optional counts describe all entries in the snapshot. No new entries are added.
 */
OMNIBLE_API OmniBleStatus OmniBle_RefreshScanSnapshot(
    OmniBleScanSnapshot snapshot, int scan_timeout_ms,
    size_t* refreshed_count, size_t* missing_count);

/*
 * Connects directly to a device retained by a scan snapshot, without starting a
 * second scan. A snapshot device can be used by only one connected session at a
 * time across snapshots with the same address; disconnecting or destroying the handle releases it.
 */
OMNIBLE_API OmniBleStatus OmniBle_ConnectFromScanSnapshot(
    OmniBleHandle handle,
    OmniBleScanSnapshot snapshot,
    size_t device_index);

/* Releases the caller's reference to a scan snapshot. Passing NULL is allowed. */
OMNIBLE_API void OmniBle_DestroyScanSnapshot(OmniBleScanSnapshot snapshot);

/*
 * Connects to each selected snapshot device, sends the A001 Wi-Fi command, then
 * polls A002 on the same connection until the device reports a non-empty IP.
 * This call blocks until every selected device reaches a terminal state. It
 * returns OK only when every device succeeds; the authoritative per-device
 * outcomes are written to out_results, and callback additionally reports every
 * state transition as it happens. Connection retries may perform a coalesced
 * rescan. The retry count is a library constant (3 extra attempts) and is not
 * configurable.
 * Concurrency is fixed at min(device_count, 5) workers on most platforms;
 * devices beyond the worker count are queued and start as earlier workers
 * free up. Linux runs at most one worker at a time. With more than one worker,
 * each device connects, sends A001 and polls its own A002 independently,
 * without waiting for other devices. On Linux the single worker retains all
 * accepted connections and, after every selected device's setup/A001 task
 * finishes (including failures), A002 visits accepted devices in selection
 * order, at most one query per device per round; devices in backoff are
 * skipped. When the polling thread switches devices, at least 100 ms separates
 * the previous query's completion and the next query's start, including across
 * rounds. Existing idle time counts toward this gap. The shared 30 s IP window
 * starts after this global setup barrier. The first round waits until every
 * accepted device's A001 acceptance is at least 3 s old; time already spent
 * waiting for setup is not slept again. On the multi-worker path each device's
 * 30 s IP window starts at its own A001 acceptance, with a 3 s initial delay.
 * In both modes the window only limits starting new A002 queries. A query that
 * starts before the cutoff keeps its full 5 s transaction timeout, and its
 * result is processed even if it completes after the window expires.
 * Both modes retain per-device backoff and clean up each device when it finishes.
 * Windows connection retries share a 60 s budget; each native attempt has at
 * most 30 s for device acquisition and service discovery. Cleanup may outlive
 * a logical deadline while native cancellation finishes.
 * Each device that enters CONNECTING is explicitly disconnected and its session
 * destroyed before the terminal callback, including on connection failure.
 * out_results must have room for at least device_count entries; passing a
 * smaller capacity returns BUFFER_TOO_SMALL without provisioning anything.
 * Results are written in device_indices order after every device reaches a
 * terminal state, then out_result_count is set to the number of devices
 * provisioned. When the call fails before provisioning any device (including
 * BUFFER_TOO_SMALL), out_result_count is set to 0 and out_results is left
 * untouched. Passing out_results as NULL ignores the collected results, for
 * callback-only callers; out_result_count then receives the device count.
 * device_indices, ssid and password are carried inside request.
 */
OMNIBLE_API OmniBleStatus OmniBle_ProvisionWifiBatch(
    OmniBleScanSnapshot snapshot,
    const OmniBleBatchProvisionRequest* request,
    OmniBleBatchProvisionResult* out_results,
    size_t* out_result_count,
    OmniBleBatchProvisionCallback callback,
    void* user_data);

/*
 * Enumerates the characteristics exposed by the connected peripheral.
 * This API also uses the two-pass item_count pattern described above.
 */
OMNIBLE_API OmniBleStatus OmniBle_ListCharacteristics(
    OmniBleHandle handle, OmniBleCharacteristicInfo* items, size_t* item_count);

/*
 * Reads the value of the specified characteristic.
 * service_uuid and characteristic_uuid must both be provided.
 * On success, data is allocated by the library and must be released with OmniBle_FreeMemory().
 * When the characteristic value is empty, data_size is set to 0 and *data may remain NULL.
 */
OMNIBLE_API OmniBleStatus OmniBle_Read(
    OmniBleHandle handle,
    const char* service_uuid,
    const char* characteristic_uuid,
    uint8_t** data,
    size_t* data_size);

/*
 * Writes data using ATT Write Request semantics.
 * data may be NULL only when data_size is 0.
 */
OMNIBLE_API OmniBleStatus OmniBle_WriteRequest(
    OmniBleHandle handle,
    const char* service_uuid,
    const char* characteristic_uuid,
    const uint8_t* data,
    size_t data_size);

/*
 * Writes data using ATT Write Command semantics.
 * data may be NULL only when data_size is 0.
 */
OMNIBLE_API OmniBleStatus OmniBle_WriteCommand(
    OmniBleHandle handle,
    const char* service_uuid,
    const char* characteristic_uuid,
    const uint8_t* data,
    size_t data_size);

/*
 * Configures the BLE service and characteristics used by the protocol-layer APIs below.
 * All UUID strings must be provided before calling OmniBle_ProtocolTransceive().
 */
OMNIBLE_API OmniBleStatus OmniBle_ProtocolConfigureChannel(
    OmniBleHandle handle,
    const OmniBleProtocolChannelConfig* config);

/*
 * Sends one protocol request frame and reads back the matching protocol response.
 * response_payload is allocated by the library and must be released with OmniBle_FreeMemory().
 * response_info may be NULL when the caller does not need protocol metadata.
 */
OMNIBLE_API OmniBleStatus OmniBle_ProtocolTransceive(
    OmniBleHandle handle,
    uint16_t opcode,
    const uint8_t* request_payload,
    size_t request_payload_size,
    uint8_t** response_payload,
    size_t* response_payload_size,
    OmniBleProtocolResponseInfo* response_info);

/*
 * Builds and sends the protocol command that configures the device Wi-Fi credentials.
 * password may be NULL or empty for open networks.
 */
OMNIBLE_API OmniBleStatus OmniBle_SetWifiConfig(
    OmniBleHandle handle,
    const char* ssid,
    const char* password,
    OmniBleProtocolResponseInfo* response_info);

/*
 * Reads the current device IP address through the protocol-layer API.
 * Pass buffer == NULL to query required_size first.
 */
OMNIBLE_API OmniBleStatus OmniBle_GetIpAddress(
    OmniBleHandle handle,
    char* buffer,
    size_t buffer_size,
    size_t* required_size,
    OmniBleProtocolResponseInfo* response_info);

/*
 * Subscribes to notifications or indications, then waits for one value update.
 * notify_data is allocated by the library and must be released with OmniBle_FreeMemory().
 * timeout_ms <= 0 uses the library default timeout.
 */
OMNIBLE_API OmniBleStatus OmniBle_WaitForNotification(
    OmniBleHandle handle,
    const char* notify_service_uuid,
    const char* notify_characteristic_uuid,
    int timeout_ms,
    uint8_t** notify_data,
    size_t* notify_data_size);

/*
 * Subscribes to notifications or indications, performs an ATT Write Request, then waits for one value update.
 * notify_data is allocated by the library and must be released with OmniBle_FreeMemory().
 * timeout_ms <= 0 uses the library default timeout.
 */
OMNIBLE_API OmniBleStatus OmniBle_WriteRequestAndWaitForNotification(
    OmniBleHandle handle,
    const char* write_service_uuid,
    const char* write_characteristic_uuid,
    const uint8_t* write_data,
    size_t write_data_size,
    const char* notify_service_uuid,
    const char* notify_characteristic_uuid,
    int timeout_ms,
    uint8_t** notify_data,
    size_t* notify_data_size);

/*
 * Subscribes to notifications or indications, performs an ATT Write Command, then waits for one value update.
 * notify_data is allocated by the library and must be released with OmniBle_FreeMemory().
 * timeout_ms <= 0 uses the library default timeout.
 */
OMNIBLE_API OmniBleStatus OmniBle_WriteCommandAndWaitForNotification(
    OmniBleHandle handle,
    const char* write_service_uuid,
    const char* write_characteristic_uuid,
    const uint8_t* write_data,
    size_t write_data_size,
    const char* notify_service_uuid,
    const char* notify_characteristic_uuid,
    int timeout_ms,
    uint8_t** notify_data,
    size_t* notify_data_size);

/*
 * Performs an ATT Write Request, then polls reads until a non-empty value is returned or the timeout expires.
 * read_data is allocated by the library and must be released with OmniBle_FreeMemory().
 * Pass the same UUID pair for write and read when both operations target the same characteristic.
 * timeout_ms <= 0 uses the library default timeout.
 */
OMNIBLE_API OmniBleStatus OmniBle_WriteRequestAndPollRead(
    OmniBleHandle handle,
    const char* write_service_uuid,
    const char* write_characteristic_uuid,
    const uint8_t* write_data,
    size_t write_data_size,
    const char* read_service_uuid,
    const char* read_characteristic_uuid,
    int timeout_ms,
    uint8_t** read_data,
    size_t* read_data_size);

/*
 * Sends the A001 Wi-Fi provisioning command using a write request, then polls reads for the response.
 * ssid and password are encoded as fixed-length UTF-8/ASCII fields padded on the right with 0x00.
 * This API always uses service UUID 0000ffe0-0000-1000-8000-00805f9b34fb and
 * characteristic UUID 0000ff03-0000-1000-8000-00805f9b34fb for both write and read.
 * The response uses the same fixed-length field format and is written to response.
 * timeout_ms <= 0 uses the library default timeout.
 */
OMNIBLE_API OmniBleStatus OmniBle_ConfigureWifi(
    OmniBleHandle handle,
    const char* ssid,
    const char* password,
    int timeout_ms,
    OmniBleWifiConfigResponse* response);

/*
 * Sends the A002 IP query command using a write request, then polls reads for the response.
 * This API always uses service UUID 0000ffe0-0000-1000-8000-00805f9b34fb and
 * characteristic UUID 0000ff03-0000-1000-8000-00805f9b34fb for both write and read.
 * The response contains a one-byte result field followed by a 32-byte UTF-8/ASCII text field padded with 0x00.
 * When response->result is OMNIBLE_IP_RESULT_SUCCESS, the text is written to response->ip.
 * Otherwise the text is written to response->reason.
 * timeout_ms <= 0 uses the library default timeout.
 */
OMNIBLE_API OmniBleStatus OmniBle_RequestIp(
    OmniBleHandle handle,
    int timeout_ms,
    OmniBleIpResponse* response);

/*
 * Sends the A003 Wi-Fi scan request and reassembles its continuous Notify fragments.
 *
 * The library always uses the protocol-defined UUIDs:
 *   service UUID        0000ffe0-0000-1000-8000-00805f9b34fb
 *   write UUID          0000ff03-0000-1000-8000-00805f9b34fb
 *   Notify UUID         0000ff07-0000-1000-8000-00805f9b34fb
 *
 * ssid_prefix may be NULL or empty to return all visible SSIDs. A non-empty prefix must be
 * valid UTF-8 without embedded NUL and no more than 16 bytes. The request is always encoded as
 * exactly 24 bytes: A003, Scan Time, Fragment Size, and the prefix.
 * The library enables Notify before issuing the Write Request, waits for the first fragment after
 * the write completes, then collects all fragments in order. timeout_ms <= 0 waits up to
 * scan_time_seconds + 10 seconds for the first fragment; subsequent fragment gaps time out after 1000 ms.
 *
 * On OMNIBLE_STATUS_OK, results points to a library-allocated array containing result_count
 * entries. Release it with OmniBle_FreeMemory(). Empty scan results are reported as a NULL
 * array and result_count == 0. device_status_code receives the A003 Status Code when non-NULL.
 * A non-zero device Status Code is returned as OMNIBLE_STATUS_REMOTE_ERROR.
 */
OMNIBLE_API OmniBleStatus OmniBle_ScanWifi(
    OmniBleHandle handle,
    const char* ssid_prefix,
    uint16_t scan_time_seconds,
    uint16_t fragment_size,
    int timeout_ms,
    OmniBleWifiScanResult** results,
    size_t* result_count,
    uint8_t* device_status_code);

/*
 * Sends the A004 wrist Bluetooth sync command using a write request on characteristic FF06.
 * device_names must point to device_count UTF-8/ASCII strings, each 1..32 bytes long.
 * This API accepts 1..11 device names. The pairing interface supports at most
 * 10 slave devices. It writes the encoded request to:
 *   service UUID        0000ffe0-0000-1000-8000-00805f9b34fb
 *   characteristic UUID 0000ff06-0000-1000-8000-00805f9b34fb
 * The required ATT MTU is computed from the actual request payload (payload + 3 bytes);
 * when the negotiated ATT MTU is known and too small, the request is rejected locally.
 * The largest frame (11 names of 32 bytes) requires an MTU of 374.
 * Success means the device accepted the write request; ATT Error Response is reported as a write failure.
 */
OMNIBLE_API OmniBleStatus OmniBle_SyncWristBluetoothNames(
    OmniBleHandle handle,
    const char* const* device_names,
    size_t device_count);

/* Frees buffers returned by OmniBle_Read() and other data-returning APIs. Passing NULL is allowed. */
OMNIBLE_API void OmniBle_FreeMemory(void* memory);

/*
 * Retrieves the last error string associated with the handle.
 * Pass buffer == NULL to query the required_size first.
 * Returns OMNIBLE_STATUS_BUFFER_TOO_SMALL when buffer_size is insufficient.
 */
OMNIBLE_API OmniBleStatus OmniBle_GetLastError(
    OmniBleHandle handle, char* buffer, size_t buffer_size, size_t* required_size);

/*
 * Enables or disables native diagnostic logging at runtime.
 * When log_file_path is non-NULL and non-empty, diagnostic lines are appended to that file.
 * When enable_trace is non-zero, detailed trace logging (batch lifecycle, protocol I/O,
 * connection retries, IP polling) is enabled in addition to diagnostic logging.
 * Pass enable_trace=0 and log_file_path=NULL to disable all logging.
 * This API is safe to call at any time; the effect is immediate and thread-safe.
 */
OMNIBLE_API void OmniBle_EnableDiagnostics(const char* log_file_path, int enable_trace);

#ifdef __cplusplus
}
#endif

#endif
