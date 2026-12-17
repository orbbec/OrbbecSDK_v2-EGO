// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file OmniBle.h
 * @brief Public C API for BLE discovery, GATT operations, and Wi-Fi provisioning.
 */
#pragma once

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

/** @brief Opaque handle for one OmniBle session instance. */
typedef void *OmniBleHandle;

/** @brief Opaque, immutable collection of peripherals discovered by one BLE scan. */
typedef void *OmniBleScanSnapshot;

/** @brief Return codes for all OmniBle C API calls. */
typedef enum OmniBleStatus {
    OMNIBLE_STATUS_OK                    = 0,  /**< Operation succeeded. */
    OMNIBLE_STATUS_INVALID_ARGUMENT      = 1,  /**< An argument is invalid. */
    OMNIBLE_STATUS_ADAPTER_NOT_FOUND     = 2,  /**< No BLE adapter was found. */
    OMNIBLE_STATUS_DEVICE_NOT_FOUND      = 3,  /**< The requested device was not found. */
    OMNIBLE_STATUS_NOT_CONNECTED         = 4,  /**< The session is not connected. */
    OMNIBLE_STATUS_BUFFER_TOO_SMALL      = 5,  /**< The caller's buffer is too small. */
    OMNIBLE_STATUS_BLUETOOTH_UNAVAILABLE = 6,  /**< Bluetooth is unavailable. */
    OMNIBLE_STATUS_OPERATION_FAILED      = 7,  /**< The operation failed. */
    OMNIBLE_STATUS_TIMEOUT               = 8,  /**< The operation timed out. */
    OMNIBLE_STATUS_PROTOCOL_ERROR        = 9,  /**< The protocol response is invalid. */
    OMNIBLE_STATUS_REMOTE_ERROR          = 10, /**< The device reported an error. */
    OMNIBLE_STATUS_NOT_CONFIGURED        = 11  /**< The requested configuration is absent. */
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
#define OMNIBLE_A004_DEVICE_NAME_MAX_LENGTH 32
/** @brief Largest A004 frame: 11 names x 32 bytes + 3 bytes ATT overhead.
 * The actual requirement is computed from the request payload (payload + 3). */
#define OMNIBLE_A004_REQUIRED_MTU 275

/**
 * @brief Fixed buffer sizes used by the public structs below.
 * All string buffers include the trailing NUL terminator.
 */

/** @brief Characteristic capability information returned by omnible_list_characteristics(). */
typedef struct OmniBleCharacteristicInfo {
    /** @brief Service UUID that owns the characteristic. */
    char service_uuid[OMNIBLE_UUID_MAX_LENGTH];
    /** @brief Characteristic UUID inside the service. */
    char characteristic_uuid[OMNIBLE_UUID_MAX_LENGTH];
    /** @brief Non-zero when the characteristic supports read. */
    uint8_t can_read;
    /** @brief Non-zero when ATT Write Request is supported. */
    uint8_t can_write_request;
    /** @brief Non-zero when ATT Write Command is supported. */
    uint8_t can_write_command;
    /** @brief Non-zero when notifications are supported. */
    uint8_t can_notify;
    /** @brief Non-zero when indications are supported. */
    uint8_t can_indicate;
} OmniBleCharacteristicInfo;

/** @brief Device information returned by omnible_scan_devices(). */
typedef struct OmniBleDeviceInfo {
    /** @brief Advertised device name, or empty when unavailable. */
    char device_name[OMNIBLE_DEVICE_NAME_MAX_LENGTH];
    /** @brief Device MAC address or platform address string. */
    char device_address[OMNIBLE_DEVICE_ADDRESS_MAX_LENGTH];
    /** @brief RSSI captured during the scan. */
    int16_t rssi;
    /** @brief Non-zero when the device is reported as connectable. */
    uint8_t is_connectable;
} OmniBleDeviceInfo;

/** @brief Realtime scan event type reported by omnible_scan_devices_realtime(). */
typedef enum OmniBleScanEventType {
    OMNIBLE_SCAN_EVENT_FOUND   = 0, /**< A device was discovered. */
    OMNIBLE_SCAN_EVENT_UPDATED = 1  /**< A device's scan information changed. */
} OmniBleScanEventType;

/**
 * @brief Callback invoked as scan results arrive during omnible_scan_devices_realtime().
 *
 * @param[in] device Discovered device information.
 * @param[in] event_type Whether the device was found or updated.
 * @param[in] user_data Opaque value passed to omnible_scan_devices_realtime().
 */
typedef void (*OmniBleScanResultCallback)(const OmniBleDeviceInfo *device, OmniBleScanEventType event_type, void *user_data);

/** @brief Lifecycle state reported by omnible_provision_wifi_batch(). */
typedef enum OmniBleBatchProvisionState {
    OMNIBLE_BATCH_PROVISION_QUEUED        = 0, /**< Waiting for a worker slot. */
    OMNIBLE_BATCH_PROVISION_CONNECTING    = 1, /**< Connecting to the device. */
    OMNIBLE_BATCH_PROVISION_PROVISIONING  = 2, /**< Sending Wi-Fi credentials. */
    OMNIBLE_BATCH_PROVISION_SUCCEEDED     = 3, /**< Provisioning completed successfully. */
    OMNIBLE_BATCH_PROVISION_FAILED        = 4, /**< Provisioning failed. */
    OMNIBLE_BATCH_PROVISION_REQUESTING_IP = 5  /**< Waiting for the device IP address. */
} OmniBleBatchProvisionState;

/** @brief Inputs for the synchronous, bounded-concurrency Wi-Fi provisioning batch. */
typedef struct OmniBleBatchProvisionRequest {
    /** @brief Indices of the snapshot devices to provision. Each index must appear at
     * most once and must be below the snapshot's device count. */
    const size_t *device_indices;
    /** @brief Number of entries in device_indices. */
    size_t device_count;
    /** @brief Wi-Fi network to configure on every selected device. */
    const char *ssid;
    /** @brief Wi-Fi password to configure on every selected device. */
    const char *password;
    /** @brief Maximum simultaneous GATT connections during the batch. A value of 0
     * keeps the library default (5 on all platforms except Linux which is 1).
     * Values exceeding the platform default are clamped to the default. Lower
     * values trade throughput for reliability/probing. */
    size_t connection_limit;
} OmniBleBatchProvisionRequest;

/**
 * @brief Per-device progress and terminal result reported by a Wi-Fi provisioning
 * batch, both through the optional callback and through the out_results array.
 */
typedef struct OmniBleBatchProvisionResult {
    /** @brief Index into the scan snapshot passed to omnible_provision_wifi_batch(). */
    size_t device_index;
    /** @brief Device information captured at batch start from the refreshed snapshot. */
    OmniBleDeviceInfo device;
    /** @brief Current provisioning state. */
    OmniBleBatchProvisionState state;
    /** @brief Terminal operation status. It is OK while the device is still pending. */
    OmniBleStatus status;
    /** @brief Device-defined result from the A001 response, when one was received. */
    uint8_t wifi_result;
    /** @brief Library or device failure reason. Empty while the operation is pending. */
    char reason[OMNIBLE_REASON_FIELD_LENGTH + 1];
    /** @brief Time spent waiting for a worker slot, then per-device operation durations. */
    uint64_t queue_elapsed_ms;
    /** @brief Time spent connecting to the device. */
    uint64_t connect_elapsed_ms;
    /** @brief Time spent configuring Wi-Fi. */
    uint64_t configure_elapsed_ms;
    /** @brief Total elapsed time for this device. */
    uint64_t total_elapsed_ms;
    /** @brief Device-defined result from the final A002 response, when one was received. */
    uint8_t ip_result;
    /** @brief IP address returned by A002 when provisioning completes successfully. */
    char ip[OMNIBLE_IP_FIELD_LENGTH + 1];
    /** @brief Time in the batch IP phase, including any remaining initial settle delay. */
    uint64_t ip_elapsed_ms;
} OmniBleBatchProvisionResult;

/**
 * @brief Optional progress notification for a Wi-Fi provisioning batch. Invoked for
 * every state transition of every selected device. Callbacks may run
 * concurrently on batch worker threads and must return promptly. Passing NULL
 * skips the notifications; per-device final results are still available
 * through out_results. When the batch also fills out_results, the terminal
 * SUCCEEDED/FAILED callback always precedes the call's return.
 *
 * @param[in] result Current per-device progress or terminal result.
 * @param[in] user_data Opaque value passed to omnible_provision_wifi_batch().
 */
typedef void (*OmniBleBatchProvisionCallback)(const OmniBleBatchProvisionResult *result, void *user_data);

/** @brief Application-layer protocol opcodes described by the BLE protocol document. */
typedef enum OmniBleProtocolOpcode {
    OMNIBLE_PROTOCOL_OPCODE_SET_WIFI_CONFIG = 0x0001, /**< Configure Wi-Fi credentials. */
    OMNIBLE_PROTOCOL_OPCODE_GET_IP_ADDRESS  = 0x0002  /**< Query the device IP address. */
} OmniBleProtocolOpcode;

/** @brief Protocol channel selection for document-defined request/response traffic. */
typedef struct OmniBleProtocolChannelConfig {
    /** @brief Service UUID that owns the protocol characteristics. */
    char service_uuid[OMNIBLE_UUID_MAX_LENGTH];
    /** @brief Characteristic UUID used for request writes. */
    char write_characteristic_uuid[OMNIBLE_UUID_MAX_LENGTH];
    /** @brief Characteristic UUID used for response reads. */
    char read_characteristic_uuid[OMNIBLE_UUID_MAX_LENGTH];
    /** @brief Total time to wait for a matching response. 0 uses the library default. */
    uint32_t response_timeout_ms;
    /** @brief Delay between response polls. 0 uses the library default. */
    uint32_t poll_interval_ms;
} OmniBleProtocolChannelConfig;

/** @brief Metadata returned by protocol-layer operations. */
typedef struct OmniBleProtocolResponseInfo {
    /** @brief Response opcode echoed by the device. */
    uint16_t opcode;
    /** @brief Response request identifier echoed by the device. */
    uint16_t request_id;
    /** @brief Device-defined status code from the protocol response. */
    uint16_t device_error_code;
} OmniBleProtocolResponseInfo;

/** @brief Wi-Fi provisioning response returned by omnible_configure_wifi(). */
typedef struct OmniBleWifiConfigResponse {
    /** @brief 0 means success, 1 means failure. */
    uint8_t result;
    /** @brief Failure reason text, or the success message returned by the device. */
    char reason[OMNIBLE_WIFI_REASON_FIELD_LENGTH + 1];
} OmniBleWifiConfigResponse;

/** @brief Device result codes returned by omnible_request_ip(). */
typedef enum OmniBleIpResult {
    OMNIBLE_IP_RESULT_SUCCESS          = 0, /**< An IP address is available. */
    OMNIBLE_IP_RESULT_NOT_CONFIGURED   = 1, /**< Wi-Fi has not been configured. */
    OMNIBLE_IP_RESULT_CONFIGURING      = 2, /**< Wi-Fi configuration is in progress. */
    OMNIBLE_IP_RESULT_CONFIGURE_FAILED = 3  /**< Wi-Fi configuration failed. */
} OmniBleIpResult;

/** @brief IP query response returned by omnible_request_ip(). */
typedef struct OmniBleIpResponse {
    /** @brief One of the OmniBleIpResult values. */
    uint8_t result;
    /** @brief IPv4 or other device-reported IP text when result is success. */
    char ip[OMNIBLE_IP_FIELD_LENGTH + 1];
    /** @brief Failure or status text when result is not success. */
    char reason[OMNIBLE_IP_FIELD_LENGTH + 1];
} OmniBleIpResponse;

/** @brief One SSID returned by the A003 Wi-Fi scan command. */
typedef struct OmniBleWifiScanResult {
    /** @brief UTF-8 SSID, NUL terminated. The protocol value is limited to 32 bytes. */
    char ssid[OMNIBLE_A003_MAX_SSID_LENGTH + 1];
} OmniBleWifiScanResult;

/**
 * @brief Initializes the Android JVM bridge used by the BLE backend.
 * Call this once from JNI_OnLoad() before using any other OmniBle API on Android.
 *
 * @param[in] java_vm JavaVM pointer supplied by JNI_OnLoad.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
#if defined(__ANDROID__)
OMNIBLE_API OmniBleStatus omnible_android_initialize_java_vm(void *java_vm);
#endif

/**
 * @brief Creates a new BLE session handle.
 * out_handle must not be NULL. Destroy the returned handle with omnible_destroy().
 *
 * @param[out] out_handle Receives the new session handle.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_create(OmniBleHandle *out_handle);

/**
 * @brief Destroys a session handle. Passing NULL is allowed.
 *
 * @param[in] handle BLE session handle.
 */
OMNIBLE_API void omnible_destroy(OmniBleHandle handle);

/**
 * @brief Scans and connects to the strongest connectable device whose name matches device_name.
 * scan_timeout_ms <= 0 uses the library default scan timeout.
 * Any existing connection on the same handle is closed first.
 *
 * @param[in] handle BLE session handle.
 * @param[in] device_name Advertised device name to match.
 * @param[in] scan_timeout_ms Scan timeout in milliseconds; nonpositive uses the library default.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_connect_by_name(OmniBleHandle handle, const char *device_name, int scan_timeout_ms);

/**
 * @brief Scans and connects to the strongest connectable device whose address matches device_address.
 * scan_timeout_ms <= 0 uses the library default scan timeout.
 * Any existing connection on the same handle is closed first.
 *
 * @param[in] handle BLE session handle.
 * @param[in] device_address Platform device address to match.
 * @param[in] scan_timeout_ms Scan timeout in milliseconds; nonpositive uses the library default.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_connect_by_address(OmniBleHandle handle, const char *device_address, int scan_timeout_ms);

/**
 * @brief Disconnects the current peripheral if one is connected.
 *
 * @param[in] handle BLE session handle.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_disconnect(OmniBleHandle handle);

/**
 * @brief Writes 1 to connected when a peripheral is connected, otherwise writes 0.
 *
 * @param[in] handle BLE session handle.
 * @param[out] connected Receives 1 when connected, otherwise 0.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_is_connected(OmniBleHandle handle, int *connected);

/**
 * @brief Returns the negotiated MTU of the current connection.
 *
 * @param[in] handle BLE session handle.
 * @param[out] mtu Receives the negotiated ATT MTU.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_get_mtu(OmniBleHandle handle, uint16_t *mtu);

/**
 * @brief Scans for nearby BLE devices.
 * Use a two-pass call pattern:
 *   1. pass items == NULL to query the required item_count
 *   2. allocate an array and call again to receive the results
 * Returns OMNIBLE_STATUS_BUFFER_TOO_SMALL when the provided array is too small.
 *
 * @param[in] handle BLE session handle.
 * @param[in] scan_timeout_ms Scan timeout in milliseconds; nonpositive uses the library default.
 * @param[out] items Destination array; NULL queries the required count.
 * @param[in,out] item_count Input array capacity and output item count.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_scan_devices(OmniBleHandle handle, int scan_timeout_ms, OmniBleDeviceInfo *items, size_t *item_count);

/**
 * @brief Scans for nearby BLE devices and reports matching results in real time through callback.
 * The callback may be invoked from a backend-managed worker thread and must return quickly.
 * Do not call OmniBle APIs with the same handle from inside the callback.
 * When out_items is not NULL, the library allocates the final deduplicated result array and the caller
 * must release it with omnible_free_memory().
 *
 * @param[in] handle BLE session handle.
 * @param[in] scan_timeout_ms Scan timeout in milliseconds; nonpositive uses the library default.
 * @param[in] callback Optional callback for progress or scan results.
 * @param[in] user_data Opaque value passed to the callback.
 * @param[out] out_items Receives a library-allocated array; release with omnible_free_memory().
 * @param[out] out_item_count Receives the number of scanned devices.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_scan_devices_realtime(OmniBleHandle handle, int scan_timeout_ms, OmniBleScanResultCallback callback, void *user_data,
                                                        OmniBleDeviceInfo **out_items, size_t *out_item_count);

/**
 * @brief Performs one scan and retains the platform-native peripheral objects for
 * direct use by independent connection sessions. Destroy the snapshot after all
 * sessions and batch operations that use it have completed.
 *
 * @param[in] scan_timeout_ms Scan timeout in milliseconds; nonpositive uses the library default.
 * @param[out] out_snapshot Receives the new scan snapshot.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_create_scan_snapshot(int scan_timeout_ms, OmniBleScanSnapshot *out_snapshot);

/**
 * @brief Returns devices in a scan snapshot using the same two-pass convention as
 * omnible_scan_devices(). The device index is stable for the snapshot lifetime.
 *
 * @param[in] snapshot Scan snapshot.
 * @param[out] items Destination array; NULL queries the required count.
 * @param[in,out] item_count Input array capacity and output item count.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_get_scan_snapshot_devices(OmniBleScanSnapshot snapshot, OmniBleDeviceInfo *items, size_t *item_count);

/**
 * @brief Rescans and merges entries by Bluetooth address, preserving snapshot indices.
 * Found, unleased entries are refreshed; missing entries are retained for direct
 * connection and recorded as stale. Leased entries are never replaced.
 * Optional counts describe all entries in the snapshot. No new entries are added.
 *
 * @param[in] snapshot Scan snapshot.
 * @param[in] scan_timeout_ms Scan timeout in milliseconds; nonpositive uses the library default.
 * @param[out] refreshed_count Optional count of refreshed entries.
 * @param[out] missing_count Optional count of missing entries.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_refresh_scan_snapshot(OmniBleScanSnapshot snapshot, int scan_timeout_ms, size_t *refreshed_count, size_t *missing_count);

/**
 * @brief Connects directly to a device retained by a scan snapshot, without starting a
 * second scan. A snapshot device can be used by only one connected session at a
 * time across snapshots with the same address; disconnecting or destroying the handle releases it.
 *
 * @param[in] handle BLE session handle.
 * @param[in] snapshot Scan snapshot.
 * @param[in] device_index Index of the device in the snapshot.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_connect_from_scan_snapshot(OmniBleHandle handle, OmniBleScanSnapshot snapshot, size_t device_index);

/**
 * @brief Releases the caller's reference to a scan snapshot. Passing NULL is allowed.
 *
 * @param[in] snapshot Scan snapshot.
 */
OMNIBLE_API void omnible_destroy_scan_snapshot(OmniBleScanSnapshot snapshot);

/**
 * @brief Connects to each selected snapshot device, sends the A001 Wi-Fi command, then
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
 *
 * @param[in] snapshot Scan snapshot.
 * @param[in] request Batch provisioning request.
 * @param[out] out_results Optional destination for per-device results.
 * @param[in,out] out_result_count Input result capacity and output result count.
 * @param[in] callback Optional callback for progress or scan results.
 * @param[in] user_data Opaque value passed to the callback.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_provision_wifi_batch(OmniBleScanSnapshot snapshot, const OmniBleBatchProvisionRequest *request,
                                                       OmniBleBatchProvisionResult *out_results, size_t *out_result_count,
                                                       OmniBleBatchProvisionCallback callback, void *user_data);

/**
 * @brief Enumerates the characteristics exposed by the connected peripheral.
 * This API also uses the two-pass item_count pattern described above.
 *
 * @param[in] handle BLE session handle.
 * @param[out] items Destination array; NULL queries the required count.
 * @param[in,out] item_count Input array capacity and output item count.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_list_characteristics(OmniBleHandle handle, OmniBleCharacteristicInfo *items, size_t *item_count);

/**
 * @brief Reads the value of the specified characteristic.
 * service_uuid and characteristic_uuid must both be provided.
 * On success, data is allocated by the library and must be released with omnible_free_memory().
 * When the characteristic value is empty, data_size is set to 0 and *data may remain NULL.
 *
 * @param[in] handle BLE session handle.
 * @param[in] service_uuid Service UUID.
 * @param[in] characteristic_uuid Characteristic UUID.
 * @param[out] data Receives library-allocated characteristic data; release with omnible_free_memory().
 * @param[out] data_size Receives the data size in bytes.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_read(OmniBleHandle handle, const char *service_uuid, const char *characteristic_uuid, uint8_t **data, size_t *data_size);

/**
 * @brief Writes data using ATT Write Request semantics.
 * data may be NULL only when data_size is 0.
 *
 * @param[in] handle BLE session handle.
 * @param[in] service_uuid Service UUID.
 * @param[in] characteristic_uuid Characteristic UUID.
 * @param[in] data Bytes to write; NULL is allowed only when data_size is zero.
 * @param[in] data_size Number of bytes to write.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_write_request(OmniBleHandle handle, const char *service_uuid, const char *characteristic_uuid, const uint8_t *data,
                                                size_t data_size);

/**
 * @brief Writes data using ATT Write Command semantics.
 * data may be NULL only when data_size is 0.
 *
 * @param[in] handle BLE session handle.
 * @param[in] service_uuid Service UUID.
 * @param[in] characteristic_uuid Characteristic UUID.
 * @param[in] data Bytes to write; NULL is allowed only when data_size is zero.
 * @param[in] data_size Number of bytes to write.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_write_command(OmniBleHandle handle, const char *service_uuid, const char *characteristic_uuid, const uint8_t *data,
                                                size_t data_size);

/**
 * @brief Configures the BLE service and characteristics used by the protocol-layer APIs below.
 * All UUID strings must be provided before calling omnible_protocol_transceive().
 *
 * @param[in] handle BLE session handle.
 * @param[in] config Protocol channel configuration.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_protocol_configure_channel(OmniBleHandle handle, const OmniBleProtocolChannelConfig *config);

/**
 * @brief Sends one protocol request frame and reads back the matching protocol response.
 * response_payload is allocated by the library and must be released with omnible_free_memory().
 * response_info may be NULL when the caller does not need protocol metadata.
 *
 * @param[in] handle BLE session handle.
 * @param[in] opcode Protocol command opcode.
 * @param[in] request_payload Request payload bytes.
 * @param[in] request_payload_size Request payload size in bytes.
 * @param[out] response_payload Receives library-allocated response bytes; release with omnible_free_memory().
 * @param[out] response_payload_size Receives the response payload size in bytes.
 * @param[out] response_info Optional protocol response metadata.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_protocol_transceive(OmniBleHandle handle, uint16_t opcode, const uint8_t *request_payload, size_t request_payload_size,
                                                      uint8_t **response_payload, size_t *response_payload_size, OmniBleProtocolResponseInfo *response_info);

/**
 * @brief Builds and sends the protocol command that configures the device Wi-Fi credentials.
 * password may be NULL or empty for open networks.
 *
 * @param[in] handle BLE session handle.
 * @param[in] ssid Wi-Fi network name.
 * @param[in] password Wi-Fi password; see the operation's rules for open networks.
 * @param[out] response_info Optional protocol response metadata.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_set_wifi_config(OmniBleHandle handle, const char *ssid, const char *password, OmniBleProtocolResponseInfo *response_info);

/**
 * @brief Reads the current device IP address through the protocol-layer API.
 * Pass buffer == NULL to query required_size first.
 *
 * @param[in] handle BLE session handle.
 * @param[out] buffer Destination buffer; NULL queries the required size.
 * @param[in] buffer_size Destination buffer capacity in bytes.
 * @param[out] required_size Receives the required buffer size in bytes.
 * @param[out] response_info Optional protocol response metadata.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_get_ip_address(OmniBleHandle handle, char *buffer, size_t buffer_size, size_t *required_size,
                                                 OmniBleProtocolResponseInfo *response_info);

/**
 * @brief Subscribes to notifications or indications, then waits for one value update.
 * notify_data is allocated by the library and must be released with omnible_free_memory().
 * timeout_ms <= 0 uses the library default timeout.
 *
 * @param[in] handle BLE session handle.
 * @param[in] notify_service_uuid Service UUID of the notification characteristic.
 * @param[in] notify_characteristic_uuid Notification characteristic UUID.
 * @param[in] timeout_ms Operation timeout in milliseconds; nonpositive uses the library default.
 * @param[out] notify_data Receives library-allocated notification data; release with omnible_free_memory().
 * @param[out] notify_data_size Receives the notification data size in bytes.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_wait_for_notification(OmniBleHandle handle, const char *notify_service_uuid, const char *notify_characteristic_uuid,
                                                        int timeout_ms, uint8_t **notify_data, size_t *notify_data_size);

/**
 * @brief Subscribes to notifications or indications, performs an ATT Write Request, then waits for one value update.
 * notify_data is allocated by the library and must be released with omnible_free_memory().
 * timeout_ms <= 0 uses the library default timeout.
 *
 * @param[in] handle BLE session handle.
 * @param[in] write_service_uuid Service UUID of the write characteristic.
 * @param[in] write_characteristic_uuid Write characteristic UUID.
 * @param[in] write_data Bytes to write; NULL is allowed only when write_data_size is zero.
 * @param[in] write_data_size Number of bytes to write.
 * @param[in] notify_service_uuid Service UUID of the notification characteristic.
 * @param[in] notify_characteristic_uuid Notification characteristic UUID.
 * @param[in] timeout_ms Operation timeout in milliseconds; nonpositive uses the library default.
 * @param[out] notify_data Receives library-allocated notification data; release with omnible_free_memory().
 * @param[out] notify_data_size Receives the notification data size in bytes.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_write_request_and_wait_for_notification(OmniBleHandle handle, const char *write_service_uuid,
                                                                          const char *write_characteristic_uuid, const uint8_t *write_data,
                                                                          size_t write_data_size, const char *notify_service_uuid,
                                                                          const char *notify_characteristic_uuid, int timeout_ms, uint8_t **notify_data,
                                                                          size_t *notify_data_size);

/**
 * @brief Subscribes to notifications or indications, performs an ATT Write Command, then waits for one value update.
 * notify_data is allocated by the library and must be released with omnible_free_memory().
 * timeout_ms <= 0 uses the library default timeout.
 *
 * @param[in] handle BLE session handle.
 * @param[in] write_service_uuid Service UUID of the write characteristic.
 * @param[in] write_characteristic_uuid Write characteristic UUID.
 * @param[in] write_data Bytes to write; NULL is allowed only when write_data_size is zero.
 * @param[in] write_data_size Number of bytes to write.
 * @param[in] notify_service_uuid Service UUID of the notification characteristic.
 * @param[in] notify_characteristic_uuid Notification characteristic UUID.
 * @param[in] timeout_ms Operation timeout in milliseconds; nonpositive uses the library default.
 * @param[out] notify_data Receives library-allocated notification data; release with omnible_free_memory().
 * @param[out] notify_data_size Receives the notification data size in bytes.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_write_command_and_wait_for_notification(OmniBleHandle handle, const char *write_service_uuid,
                                                                          const char *write_characteristic_uuid, const uint8_t *write_data,
                                                                          size_t write_data_size, const char *notify_service_uuid,
                                                                          const char *notify_characteristic_uuid, int timeout_ms, uint8_t **notify_data,
                                                                          size_t *notify_data_size);

/**
 * @brief Performs an ATT Write Request, then polls reads until a non-empty value is returned or the timeout expires.
 * read_data is allocated by the library and must be released with omnible_free_memory().
 * Pass the same UUID pair for write and read when both operations target the same characteristic.
 * timeout_ms <= 0 uses the library default timeout.
 *
 * @param[in] handle BLE session handle.
 * @param[in] write_service_uuid Service UUID of the write characteristic.
 * @param[in] write_characteristic_uuid Write characteristic UUID.
 * @param[in] write_data Bytes to write; NULL is allowed only when write_data_size is zero.
 * @param[in] write_data_size Number of bytes to write.
 * @param[in] read_service_uuid Service UUID of the read characteristic.
 * @param[in] read_characteristic_uuid Read characteristic UUID.
 * @param[in] timeout_ms Operation timeout in milliseconds; nonpositive uses the library default.
 * @param[out] read_data Receives library-allocated read data; release with omnible_free_memory().
 * @param[out] read_data_size Receives the read data size in bytes.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_write_request_and_poll_read(OmniBleHandle handle, const char *write_service_uuid, const char *write_characteristic_uuid,
                                                              const uint8_t *write_data, size_t write_data_size, const char *read_service_uuid,
                                                              const char *read_characteristic_uuid, int timeout_ms, uint8_t **read_data,
                                                              size_t *read_data_size);

/**
 * @brief Sends the A001 Wi-Fi provisioning command using a write request, then polls reads for the response.
 * ssid and password are encoded as fixed-length UTF-8/ASCII fields padded on the right with 0x00.
 * This API always uses service UUID 0000ffe0-0000-1000-8000-00805f9b34fb and
 * characteristic UUID 0000ff03-0000-1000-8000-00805f9b34fb for both write and read.
 * The response uses the same fixed-length field format and is written to response.
 * timeout_ms <= 0 uses the library default timeout.
 *
 * @param[in] handle BLE session handle.
 * @param[in] ssid Wi-Fi network name.
 * @param[in] password Wi-Fi password; see the operation's rules for open networks.
 * @param[in] timeout_ms Operation timeout in milliseconds; nonpositive uses the library default.
 * @param[out] response Receives the device response.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_configure_wifi(OmniBleHandle handle, const char *ssid, const char *password, int timeout_ms,
                                                 OmniBleWifiConfigResponse *response);

/**
 * @brief Sends the A002 IP query command using a write request, then polls reads for the response.
 * This API always uses service UUID 0000ffe0-0000-1000-8000-00805f9b34fb and
 * characteristic UUID 0000ff03-0000-1000-8000-00805f9b34fb for both write and read.
 * The response contains a one-byte result field followed by a 32-byte UTF-8/ASCII text field padded with 0x00.
 * When response->result is OMNIBLE_IP_RESULT_SUCCESS, the text is written to response->ip.
 * Otherwise the text is written to response->reason.
 * timeout_ms <= 0 uses the library default timeout.
 *
 * @param[in] handle BLE session handle.
 * @param[in] timeout_ms Operation timeout in milliseconds; nonpositive uses the library default.
 * @param[out] response Receives the device response.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_request_ip(OmniBleHandle handle, int timeout_ms, OmniBleIpResponse *response);

/**
 * @brief Sends the A003 Wi-Fi scan request and reassembles its continuous Notify fragments.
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
 * entries. Release it with omnible_free_memory(). Empty scan results are reported as a NULL
 * array and result_count == 0. device_status_code receives the A003 Status Code when non-NULL.
 * A non-zero device Status Code is returned as OMNIBLE_STATUS_REMOTE_ERROR.
 *
 * @param[in] handle BLE session handle.
 * @param[in] ssid_prefix Optional SSID prefix filter.
 * @param[in] scan_time_seconds Requested Wi-Fi scan duration in seconds.
 * @param[in] fragment_size Requested Wi-Fi scan fragment size.
 * @param[in] timeout_ms Operation timeout in milliseconds; nonpositive uses the library default.
 * @param[out] results Receives a library-allocated result array; release with omnible_free_memory().
 * @param[out] result_count Receives the number of Wi-Fi scan results.
 * @param[out] device_status_code Optional device-defined Wi-Fi scan status code.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_scan_wifi(OmniBleHandle handle, const char *ssid_prefix, uint16_t scan_time_seconds, uint16_t fragment_size, int timeout_ms,
                                            OmniBleWifiScanResult **results, size_t *result_count, uint8_t *device_status_code);

/**
 * @brief Sends the A004 wrist Bluetooth sync command using a write request on characteristic FF06.
 * device_names must point to device_count UTF-8/ASCII strings, each 1..32 bytes long.
 * This API requires 1..8 device names and writes the encoded request to:
 *   service UUID        0000ffe0-0000-1000-8000-00805f9b34fb
 *   characteristic UUID 0000ff06-0000-1000-8000-00805f9b34fb
 * The required ATT MTU is computed from the actual request payload (payload + 3 bytes);
 * when the negotiated ATT MTU is known and too small, the request is rejected locally.
 * The largest frame (8 names of 32 bytes) requires an MTU of 275.
 * Success means the device accepted the write request; ATT Error Response is reported as a write failure.
 *
 * @param[in] handle BLE session handle.
 * @param[in] device_names Array of device names to synchronize.
 * @param[in] device_count Number of entries in device_names.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_sync_wrist_bluetooth_names(OmniBleHandle handle, const char *const *device_names, size_t device_count);

/** Read or write an integer over the independent BLE Property Channel. Response info is optional. */
OMNIBLE_API OmniBleStatus omnible_get_int_property(OmniBleHandle handle, uint32_t property_id, int32_t *value, OmniBleProtocolResponseInfo *response_info);
OMNIBLE_API OmniBleStatus omnible_set_int_property(OmniBleHandle handle, uint32_t property_id, int32_t value, OmniBleProtocolResponseInfo *response_info);

/** Read raw structured property data. Release the returned buffer with omnible_free_memory(). */
OMNIBLE_API OmniBleStatus omnible_get_structured_data(OmniBleHandle handle, uint32_t property_id, uint8_t **data, size_t *data_size,
                                                      OmniBleProtocolResponseInfo *response_info);
/** Write raw structured property data. Recording text properties include their two-byte length prefix. */
OMNIBLE_API OmniBleStatus omnible_set_structured_data(OmniBleHandle handle, uint32_t property_id, const uint8_t *data, size_t data_size,
                                                      OmniBleProtocolResponseInfo *response_info);

/** Start or stop device-side recording. Success is the firmware property result. */
OMNIBLE_API OmniBleStatus omnible_start_recording(OmniBleHandle handle);
OMNIBLE_API OmniBleStatus omnible_stop_recording(OmniBleHandle handle);

/** Configure the recording directory or file name using UTF-8 text.
 * The directory is limited to 480 bytes and the file name to 64 bytes.
 * An empty file name restores the firmware default; an empty directory is invalid.
 */
OMNIBLE_API OmniBleStatus omnible_set_recording_directory(OmniBleHandle handle, const char *directory);
OMNIBLE_API OmniBleStatus omnible_set_recording_file_name(OmniBleHandle handle, const char *file_name);

/**
 * @brief Frees buffers returned by omnible_read() and other data-returning APIs. Passing NULL is allowed.
 *
 * @param[in] memory Library-allocated buffer to release; NULL is allowed.
 */
OMNIBLE_API void omnible_free_memory(void *memory);

/**
 * @brief Retrieves the last error string associated with the handle.
 * Pass buffer == NULL to query the required_size first.
 * Returns OMNIBLE_STATUS_BUFFER_TOO_SMALL when buffer_size is insufficient.
 *
 * @param[in] handle BLE session handle.
 * @param[out] buffer Destination buffer; NULL queries the required size.
 * @param[in] buffer_size Destination buffer capacity in bytes.
 * @param[out] required_size Receives the required buffer size in bytes.
 *
 * @return OMNIBLE_STATUS_OK on success, otherwise an error status.
 */
OMNIBLE_API OmniBleStatus omnible_get_last_error(OmniBleHandle handle, char *buffer, size_t buffer_size, size_t *required_size);

/**
 * @brief Enables or disables native diagnostic logging at runtime.
 * When log_file_path is non-NULL and non-empty, diagnostic lines are appended to that file.
 * When enable_trace is non-zero, detailed trace logging (batch lifecycle, protocol I/O,
 * connection retries, IP polling) is enabled in addition to diagnostic logging.
 * Pass enable_trace=0 and log_file_path=NULL to disable all logging.
 * This API is safe to call at any time; the effect is immediate and thread-safe.
 *
 * @param[in] log_file_path Optional diagnostic log path.
 * @param[in] enable_trace Nonzero enables detailed trace logging.
 */
OMNIBLE_API void omnible_enable_diagnostics(const char *log_file_path, int enable_trace);

#ifdef __cplusplus
}
#endif
