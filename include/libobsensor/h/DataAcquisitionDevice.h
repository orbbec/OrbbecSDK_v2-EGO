// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file DataAcquisitionDevice.h
 * @brief C APIs for data-acquisition devices (Ego / EgoPro / Wrist).
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include "ObTypes.h"

typedef enum ob_quality_report_packet_state {
    OB_QUALITY_REPORT_PACKET_BEGIN = 0,
    OB_QUALITY_REPORT_PACKET_DATA = 1,
    OB_QUALITY_REPORT_PACKET_END = 2,
    OB_QUALITY_REPORT_PACKET_DONE = 3,
    OB_QUALITY_REPORT_PACKET_ERROR = 4
} ob_quality_report_packet_state;

/**
 * @brief Receive a report packet or batch result on the SDK worker thread.
 * @details Pointers remain valid only for the callback. Do not throw or call device APIs from the callback.
 *          DONE confirms the whole batch, including an empty batch. ERROR carries a message in detail.
 */
typedef void (*ob_quality_report_packet_callback)(const char *file_name, ob_quality_report_packet_state state,
                                                  const uint8_t *data, uint32_t data_size, const char *detail, void *user_data);

/** Start asynchronous export of completed SD-card quality inspection reports. */
OB_EXPORT void ob_device_start_quality_report_export(ob_device *device, ob_quality_report_packet_callback callback,
                                                      void *user_data, ob_error **error);

/**
 * @brief Stop and join the export started on this device handle.
 * @details Call before releasing user_data or starting another export on this handle.
 *          Stop may wait for device I/O.
 */
OB_EXPORT void ob_device_stop_quality_report_export(ob_device *device, ob_error **error);

/**
 * @brief Synchronize an Ego-series device clock with an external time source.
 *
 * The external time is sent through @ref OB_STRUCT_DEVICE_TIME. The device
 * firmware applies the time according to its external synchronization policy.
 * The time unit is microseconds and the round-trip-time compensation is zero.
 *
 * @param[in] device The Ego-series data-acquisition device.
 * @param[in] external_time_us External time in microseconds.
 * @param[out] error Pointer to an error object that will be set if the device
 *                   does not support writing device time or the transfer fails.
 */
OB_EXPORT void ob_device_sync_external_time(ob_device *device, uint64_t external_time_us, ob_error **error);

/**
 * @brief Set the persistent user-defined device name.
 *
 * The device receives a 32-byte null-terminated buffer.
 */
OB_EXPORT void ob_device_set_device_user_name(ob_device *device, const char *name, ob_error **error);

/**
 * @brief Get the persistent user-defined device name.
 *
 * @return Name length excluding the trailing null character.
 */
OB_EXPORT uint32_t ob_device_get_device_user_name(const ob_device *device, char *name, uint32_t name_capacity, ob_error **error);

/**
 * @brief Set the NTP server using an IPv4 or IPv6 address literal.
 * @details The string must contain at most 45 bytes excluding its terminator.
 */
OB_EXPORT void ob_device_set_ntp_server_ip(ob_device *device, const char *ip, ob_error **error);

/**
 * @brief Get the configured NTP server IP address.
 * @details Pass NULL with zero capacity to query the text length. Otherwise,
 *          capacity must include room for the null terminator.
 * @return Address length excluding the terminator.
 */
OB_EXPORT uint32_t ob_device_get_ntp_server_ip(const ob_device *device, char *ip, uint32_t ip_capacity, ob_error **error);

/** @brief Set the NTP synchronization interval in seconds. */
OB_EXPORT void ob_device_set_ntp_sync_interval_sec(ob_device *device, int32_t interval_sec, ob_error **error);

/** @brief Get the configured NTP synchronization interval in seconds. */
OB_EXPORT int32_t ob_device_get_ntp_sync_interval_sec(ob_device *device, ob_error **error);

/**
 * @brief Set the device time synchronization mode.
 * @param[in] device The device.
 * @param[in] mode The requested mode.
 * @param[out] error Set if the mode is invalid or the request fails.
 */
OB_EXPORT void ob_device_set_time_sync_mode(ob_device *device, ob_time_sync_mode mode, ob_error **error);

/**
 * @brief Read the configured time synchronization mode.
 * @param[in] device The device.
 * @param[out] mode The configured mode, written only on success.
 * @param[out] error Set if the request fails or the device returns an unknown mode.
 */
OB_EXPORT void ob_device_get_time_sync_mode(const ob_device *device, ob_time_sync_mode *mode, ob_error **error);

/**
 * @brief Schedule future exposure at an absolute UTC time.
 * @param[in] device The data-acquisition device.
 * @param[in] exposure_time_us Microseconds since 1970-01-01T00:00:00Z.
 * @param[out] error Set if the device rejects the request or the transfer fails.
 */
OB_EXPORT void ob_device_set_scheduled_exposure_time(ob_device *device, uint64_t exposure_time_us, ob_error **error);

/**
 * @brief Read the UTC-to-TSF offset for the current configuration.
 * @param[in] device The device.
 * @param[out] anchor The anchor, written only on success.
 * @param[out] error Set on failure.
 */
OB_EXPORT void ob_device_get_utc_tsf_anchor(ob_device *device, ob_utc_tsf_anchor *anchor, ob_error **error);

/**
 * @brief Get the device model type.
 *
 * The device returns a fixed 32-byte null-terminated UTF-8 buffer.
 *
 * @return Model type length excluding the trailing null character.
 */
OB_EXPORT uint32_t ob_device_get_device_model_type(const ob_device *device, char *model_type, uint32_t model_type_capacity, ob_error **error);

/**
 * @brief Get Bluetooth pairing information stored by the device.
 *
 * @details The returned Bluetooth names are not null terminated. Use
 * @ref ob_bluetooth_pairing_info::paired_device_count and each record's @ref name_length
 * to access the valid records and bytes.
 *
 * @param[in] device The device object.
 * @param[out] info The parsed pairing information.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_get_bluetooth_pairing_info(ob_device *device, ob_bluetooth_pairing_info *info, ob_error **error);

/**
 * @brief Clear all Bluetooth pairing records stored by the device.
 *
 * @param[in] device The device object.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_clear_bluetooth_pairing(ob_device *device, ob_error **error);

/**
 * @brief Set the Wi-Fi name and password on an Ego-series device.
 *
 * @param[in] device The device object.
 * @param[in] config Fixed-size Wi-Fi configuration to write.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_set_wifi_config(ob_device *device, const ob_wifi_config *config, ob_error **error);

/**
 * @brief Get the Wi-Fi name and password from an Ego-series device.
 *
 * @param[in] device The device object.
 * @param[out] config Fixed-size Wi-Fi configuration read from the device.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_get_wifi_config(ob_device *device, ob_wifi_config *config, ob_error **error);

/** @brief Enable or disable the device-side Wi-Fi function. */
OB_EXPORT void ob_device_set_wifi_enabled(ob_device *device, bool enabled, ob_error **error);

/** @brief Get whether the device-side Wi-Fi function is enabled. */
OB_EXPORT bool ob_device_is_wifi_enabled(ob_device *device, ob_error **error);

OB_EXPORT void ob_device_set_sd_card_recording_encryption_enabled(ob_device *device, bool enabled, ob_error **error);

OB_EXPORT bool ob_device_get_sd_card_recording_encryption_enabled(ob_device *device, ob_error **error);

/**
 * @brief Set the audio recording switch for device firmware and host-side recording.
 *
 * @details Controls audio in device-side recordings. For host-side recording,
 * the host application must read this switch and omit audio from its local
 * recording when the value is false. Configure before starting recording.
 *
 * @param[in] device The device object.
 * @param[in] enabled True to enable audio recording; false to disable it.
 * @param[out] error Set if the property is unsupported or the write fails.
 */
OB_EXPORT void ob_device_set_fw_recording_audio_enabled(ob_device *device, bool enabled, ob_error **error);

/**
 * @brief Get the audio recording switch for device firmware and host-side recording.
 *
 * @details For host-side recording, the host application must omit audio from
 * its local recording when this function returns false without an error.
 *
 * @param[in] device The device object.
 * @param[out] error Set if the property is unsupported or the read fails.
 * @return True if audio recording is enabled; false if disabled or an error occurs.
 */
OB_EXPORT bool ob_device_get_fw_recording_audio_enabled(ob_device *device, ob_error **error);

/**
 * @brief Set whether button-triggered recordings use the configured recording directory.
 *
 * @param[in] device The device object.
 * @param[in] enabled True to use the configured directory; false to always use the firmware default directory.
 * @param[out] error Pointer to an error object that will be set if the operation fails.
 */
OB_EXPORT void ob_device_set_button_recording_use_config_dir(ob_device *device, bool enabled, ob_error **error);

/**
 * @brief Get whether button-triggered recordings use the configured recording directory.
 *
 * @param[in] device The device object.
 * @param[out] error Pointer to an error object that will be set if the operation fails.
 * @return True if button-triggered recordings use the configured directory.
 */
OB_EXPORT bool ob_device_get_button_recording_use_config_dir(ob_device *device, ob_error **error);

/**
 * @brief Trigger the device to capture and save an image to the SD card.
 *
 * @param[in] device The device object.
 * @param[out] error Pointer to an error object that will be set if the trigger fails.
 */
OB_EXPORT void ob_device_trigger_sd_card_image_capture(ob_device *device, ob_error **error);

/**
 * @brief Trigger a device-side recording task marker.
 *
 * @param[in] device The device object.
 * @param[out] error Pointer to an error object that will be set if the trigger fails.
 */
OB_EXPORT void ob_device_trigger_recording_task_marker(ob_device *device, ob_error **error);

/**
 * @brief Set the public key for SD-card recording encryption.
 *
 * @param[in] public_key_pem PEM-encoded RSA public key (2048 or 4096 bits).
 * @param[in] public_key_pem_size PEM data size, excluding trailing '\0'.
 */
OB_EXPORT void ob_device_set_sd_card_recording_encryption_public_key(ob_device *device, const char *public_key_pem,
                                                                      uint32_t public_key_pem_size, ob_error **error);

/**
 * @brief Get the public key for SD-card recording encryption.
 *
 * @param[out] public_key_pem Output PEM buffer. Set to NULL to query the required size.
 * @param[in,out] public_key_pem_size Buffer capacity on input and PEM size on output.
 */
OB_EXPORT void ob_device_get_sd_card_recording_encryption_public_key(ob_device *device, char *public_key_pem,
                                                                      uint32_t *public_key_pem_size, ob_error **error);

/**
 * @brief Start exporting firmware log files.
 *
 * @param[in] device The device object.
 * @param[in] callback Callback to receive each log file packet.
 * @param[in] user_data User-defined data that will be returned in the callback.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_start_firmware_log_export(ob_device *device, ob_fw_log_packet_callback callback, void *user_data, ob_error **error);

/**
 * @brief Stop exporting firmware log files.
 *
 * @param[in] device The device object.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_stop_firmware_log_export(ob_device *device, ob_error **error);

/**
 * @brief Query a device-side recording session by its storage path.
 *
 * @details Each call sends the path to the device and then reads the result
 *          from the device control channel. No SDK recording-session cache is
 *          used. This API is supported only by applicable Ego-series devices.
 *
 * @param[in] device The data-acquisition device object.
 * @param[in] storage_path UTF-8 recording task directory supplied when the session was created.
 * @param[out] result The current device-side recording session result.
 * @param[out] error Pointer to an error object that will be set if the query fails.
 */
OB_EXPORT void ob_device_get_recording_session_result(ob_device *device, const char *storage_path, ob_recording_session_result *result,
                                                       ob_error **error);

/**
 * @brief Get the firmware recording profile list saved on the device.
 *
 * @param[in] device The device object.
 * @param[out] profiles Output profile buffer. Set to NULL to query the required profile count.
 * @param[in,out] profile_count Input buffer capacity when profiles is not NULL; output actual profile count.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_get_fw_record_profile_list(ob_device *device, ob_fw_record_stream_profile *profiles, uint32_t *profile_count, ob_error **error);

/**
 * @brief Set the firmware recording profile list used by device-side recording.
 *
 * @param[in] device The device object.
 * @param[in] profiles Profile list to save to firmware.
 * @param[in] profile_count Profile count.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_set_fw_record_profile_list(ob_device *device, const ob_fw_record_stream_profile *profiles, uint32_t profile_count,
                                                    ob_error **error);

/**
 * @brief Set custom device metadata from a JSON file.
 *
 * @details The SDK parses the file and sends compact UTF-8 JSON to the
 *          device. The serialized JSON content must not exceed 1000 bytes.
 *          Supported only by Ego, EgoPro, and Wrist series devices.
 *
 * @param[in] device Device object.
 * @param[in] json_file_path JSON file path.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_set_custom_metadata_from_json_file(ob_device *device, const char *json_file_path, ob_error **error);

/**
 * @brief Get the custom MCAP topic list used by firmware SD-card recording.
 *
 * @param[in] device The device object.
 * @param[out] topics Output topic buffer. Set to NULL to query the required topic count.
 * @param[in,out] topic_count Input buffer capacity when topics is not NULL; output actual topic count.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 *
 * @details Each entry maps one @ref ob_fw_recording_mcap_topic_type value to a custom UTF-8 MCAP topic.
 */
OB_EXPORT void ob_device_get_fw_record_mcap_topic_list(ob_device *device, ob_fw_recording_mcap_topic *topics, uint32_t *topic_count,
                                                        ob_error **error);

/**
 * @brief Set the complete custom MCAP topic list used by firmware SD-card recording.
 *
 * @param[in] device The device object.
 * @param[in] topics Topic entries keyed by MCAP topic type. Set to NULL only when topic_count is zero.
 * @param[in] topic_count Number of topic entries. A zero count clears the custom topic list.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 *
 * @details This operation replaces the complete list. Each topic type must occur once at most;
 *          every topic must be non-empty and NUL-terminated within its 128-byte field.
 */
OB_EXPORT void ob_device_set_fw_record_mcap_topic_list(ob_device *device, const ob_fw_recording_mcap_topic *topics, uint32_t topic_count,
                                                        ob_error **error);

/**
 * @brief Get the part-name list of the most recent firmware recording result.
 *
 * @param[in] device The device object.
 * @param[out] part_entries Output buffer. Set to NULL to query the required count.
 * @param[in,out] part_count Input buffer capacity when part_entries is not NULL; output actual count.
 * @param[out] error Pointer to an error object that will be set if the property is unsupported, the transfer fails, or the payload is invalid.
 */
OB_EXPORT void ob_device_get_fw_recording_part_list(ob_device *device, ob_fw_recording_part_entry *part_entries, uint32_t *part_count,
                                                     ob_error **error);

/**
 * @brief Set the direction key callback for devices that report key events over HID.
 *
 * @param[in] device The device object.
 * @param[in] callback The callback function to be called when a direction key event is received.
 * @param[in] user_data User-defined data that will be returned in the callback.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_set_direction_key_callback(ob_device *device, ob_device_direction_key_callback callback, void *user_data, ob_error **error);

/**
 * @brief Clear the direction key callback.
 *
 * @param[in] device The device object.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_clear_direction_key_callback(ob_device *device, ob_error **error);

/**
 * @brief Set the HID battery-information callback.
 *
 * This callback is available only on devices that report battery information over HID.
 *
 * @param[in] device The device object.
 * @param[in] callback The callback function to be called when a battery report is received.
 * @param[in] user_data User-defined data that will be returned in the callback.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_set_battery_info_callback(ob_device *device, ob_battery_info_callback callback, void *user_data, ob_error **error);

/**
 * @brief Clear the HID battery-information callback.
 *
 * @param[in] device The device object.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_clear_battery_info_callback(ob_device *device, ob_error **error);

/**
 * @brief Set the Ego device state callback.
 *
 * @param[in] device The device object.
 * @param[in] callback The callback function to be called when an Ego state report is received.
 * @param[in] user_data User-defined data that will be returned in the callback.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_set_ego_state_callback(ob_device *device, ob_ego_state_callback callback, void *user_data, ob_error **error);

/**
 * @brief Clear the Ego device state callback.
 *
 * @param[in] device The device object.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_clear_ego_state_callback(ob_device *device, ob_error **error);

/**
 * @brief Read the current Ego device state directly from the device.
 *
 * This API returns the same @ref ob_ego_state_report type as the Ego state
 * callback, but does not require registering a callback.
 *
 * @param[in] device The device object.
 * @param[out] state Current Ego device state.
 * @param[out] error Pointer to an error object that will be set if an error occurs.
 */
OB_EXPORT void ob_device_get_ego_state(ob_device *device, ob_ego_state_report *state, ob_error **error);

/**
 * @brief Set the callback invoked when an Ego firmware recording result is ready.
 */
OB_EXPORT void ob_device_set_ego_recording_result_callback(ob_device *device, ob_ego_recording_result_callback callback, void *user_data,
                                                            ob_error **error);

/**
 * @brief Clear the Ego firmware recording result callback.
 */
OB_EXPORT void ob_device_clear_ego_recording_result_callback(ob_device *device, ob_error **error);

/**
 * @brief Play a WAV audio file through the EGO device speaker.
 *
 * WAV format requirements:
 *   - Encoding:     PCM (uncompressed, format tag 1)
 *   - Channels:     Mono (1 channel)
 *   - Bit depth:    16-bit little-endian
 *   - Sample rate:  16000 Hz
 *
 * This call blocks until playback finishes or ob_device_stop_audio_playback() is called from another thread.
 * Multiple consecutive calls are supported without calling stop in between; the output session
 * remains enabled across calls and is only closed when ob_device_stop_audio_playback() is called.
 */
OB_EXPORT void ob_device_play_audio_file(ob_device *device, const char *file_path, ob_error **error);

/** @brief Stop the active EGO audio playback and close its output session. */
OB_EXPORT void ob_device_stop_audio_playback(ob_device *device, ob_error **error);

// ---- SD-card file service ------------------------------------------------

typedef enum ob_sdcard_upload_phase {
    OB_SDCARD_UPLOAD_PHASE_UNKNOWN = 0,
    OB_SDCARD_UPLOAD_PHASE_STAGING,
    OB_SDCARD_UPLOAD_PHASE_QUEUED,
    OB_SDCARD_UPLOAD_PHASE_UPLOADING,
    OB_SDCARD_UPLOAD_PHASE_READY_TO_MERGE,
    OB_SDCARD_UPLOAD_PHASE_FAILED,
    OB_SDCARD_UPLOAD_PHASE_CANCELLED
} ob_sdcard_upload_phase;

typedef enum ob_sdcard_upload_part_state {
    OB_SDCARD_UPLOAD_PART_UNKNOWN = 0,
    OB_SDCARD_UPLOAD_PART_PENDING,
    OB_SDCARD_UPLOAD_PART_UPLOADING,
    OB_SDCARD_UPLOAD_PART_SUCCEEDED,
    OB_SDCARD_UPLOAD_PART_FAILED,
    OB_SDCARD_UPLOAD_PART_NOT_EXECUTED
} ob_sdcard_upload_part_state;

typedef enum ob_sdcard_upload_submit_state {
    OB_SDCARD_UPLOAD_SUBMIT_UNKNOWN = 0,
    OB_SDCARD_UPLOAD_SUBMIT_STAGED,
    OB_SDCARD_UPLOAD_SUBMIT_ACCEPTED
} ob_sdcard_upload_submit_state;

typedef enum ob_sdcard_upload_method {
    OB_SDCARD_UPLOAD_PUT = 0,
    OB_SDCARD_UPLOAD_POST
} ob_sdcard_upload_method;

typedef struct ob_sdcard_upload_header {
    const char *name;
    const char *value;
} ob_sdcard_upload_header;

typedef struct ob_sdcard_upload_status {
    int32_t code;
    const char *message;
} ob_sdcard_upload_status;

typedef struct ob_sdcard_upload_part_result {
    uint32_t part_number;
    ob_sdcard_upload_part_state state;
    uint64_t sent_bytes;
    uint32_t http_status;
    const char *etag; /**< Value returned by the cloud, including any quotes. */
    ob_sdcard_upload_status error;
} ob_sdcard_upload_part_result;

/**
 * @brief Result of a background upload command.
 * @details status applies to this command. A successful submission fills submit_state.
 * A successful query fills phase, progress, task_error and any requested page of parts.
 * uploaded_bytes counts only parts successfully uploaded to the cloud. A successful
 * cancellation returns the resulting phase. Views in an owned result are valid
 * until release. Views in a query callback are valid for that callback only.
 */
typedef struct ob_sdcard_upload_result {
    ob_sdcard_upload_status status;
    ob_sdcard_upload_submit_state submit_state;
    ob_sdcard_upload_phase phase;
    uint64_t total_bytes;
    uint64_t uploaded_bytes;
    uint32_t total_parts;
    uint32_t succeeded_parts;
    uint32_t failed_parts;
    ob_sdcard_upload_status task_error;
    const ob_sdcard_upload_part_result *parts;
    uint32_t part_count;
    const char *next_page_token; /**< NULL at the end of the result list. */
} ob_sdcard_upload_result;

/** Check whether the SDK has a multipart upload component for this device and connection. */
OB_EXPORT bool ob_device_is_sdcard_multipart_upload_supported(ob_device *device, ob_error **error);

/** One planned byte range. Part numbers start at 1 and offsets start at 0. */
typedef struct ob_sdcard_upload_part_range {
    uint32_t part_number;
    uint64_t offset;
    uint64_t length;
} ob_sdcard_upload_part_range;

/** Unsigned upload plan. Parts remain valid until the plan is released. */
typedef struct ob_sdcard_upload_plan {
    uint64_t file_size;
    const ob_sdcard_upload_part_range *parts;
    uint32_t part_count;
} ob_sdcard_upload_plan;

/**
 * @brief Query an SD-card file's size and calculate its multipart byte ranges.
 * @param[in] path SD-card-relative path to an existing, nonempty file.
 * @return The caller-owned plan. Release it with ob_device_free_sdcard_multipart_upload_plan().
 * @details This operation requires multipart support. It reads only file metadata.
 */
OB_EXPORT const ob_sdcard_upload_plan *ob_device_get_sdcard_multipart_upload_plan(ob_device *device, const char *path, ob_error **error);

/** Release an upload plan returned by ob_device_get_sdcard_multipart_upload_plan(). */
OB_EXPORT void ob_device_free_sdcard_multipart_upload_plan(const ob_sdcard_upload_plan *plan);

/** A signed cloud request for a range from the upload plan. */
typedef struct ob_sdcard_upload_signed_part {
    ob_sdcard_upload_part_range range;
    ob_sdcard_upload_method method;
    const char *url;
    const ob_sdcard_upload_header *headers;
    uint32_t header_count;
} ob_sdcard_upload_signed_part;

typedef struct ob_sdcard_upload_query_options {
    bool include_parts;
    const char *page_token; /**< NULL for the first page. */
    uint32_t poll_interval_ms; /**< Summary interval in ms. Zero requests a single query. */
} ob_sdcard_upload_query_options;

typedef struct ob_sdcard_upload_query_t ob_sdcard_upload_query;

/**
 * @brief Receive a query result or an SDK error on a worker thread.
 * @details Pointers are borrowed for this callback only. final_update is true on
 * one-shot completion, a terminal task phase, a query rejection or a transport error.
 * Copy data needed after return. Do not throw across the C callback boundary.
 */
typedef void (*ob_sdcard_upload_query_callback)(const ob_sdcard_upload_result *result, const ob_error *error, bool final_update, void *user_data);

/**
 * @brief Submit all signed parts for an upload. The SDK partitions the plan into device requests.
 * @details Success means the device has accepted the complete plan and will upload
 * it in the background. After an uncertain submission, retry with the same order ID
 * and signed part contents. The SDK retains no plan after this call.
 * The caller owns the result, including on device rejection (status.code != 0).
 * SDK, transport and invalid response errors are reported via error.
 */
OB_EXPORT const ob_sdcard_upload_result *ob_device_submit_sdcard_upload_batch(
    ob_device *device, const char *upload_order_id, const char *path, uint64_t file_size,
    const ob_sdcard_upload_signed_part *parts, uint32_t part_count, ob_error **error);

/**
 * @brief Start callback-based querying using an application upload order ID.
 * @details NULL options polls the summary every 1000 ms, starting immediately.
 * include_parts requests one page once. The worker may call back before this call returns.
 * Release the returned handle with ob_device_stop_sdcard_multipart_upload_query().
 */
OB_EXPORT ob_sdcard_upload_query *ob_device_query_sdcard_multipart_upload(
    ob_device *device, const char *upload_order_id, const ob_sdcard_upload_query_options *options,
    ob_sdcard_upload_query_callback callback, void *user_data, ob_error **error);

/**
 * @brief Stop querying and release its handle. This only stops local monitoring.
 * @details Outside the callback, waits for in-flight work to finish. From the
 * callback, allows the current callback to return and suppresses future callbacks.
 */
OB_EXPORT void ob_device_stop_sdcard_multipart_upload_query(ob_sdcard_upload_query *query);

/** Cancel device-side upload. The caller handles cleanup of the cloud upload session. */
OB_EXPORT const ob_sdcard_upload_result *ob_device_cancel_sdcard_multipart_upload(
    ob_device *device, const char *upload_order_id, ob_error **error);

/** Release the result of a background upload command. */
OB_EXPORT void ob_device_free_sdcard_upload_result(const ob_sdcard_upload_result *result);

/**
 * @brief Query whether a path exists on the device SD card.
 *
 * @details Sends GET /api/fs/stat to the device HTTP file service (port 8080).
 *          The path is relative to /mnt/sdcard and must not be empty, contain "..";
 *          start with "/", or contain special characters.
 *
 *          If the path does not exist on the device (firmware HTTP 404),
 *          @p info.exists is set to false and @p error is NOT set.
 *          @p error is set only for communication failures or an invalid path
 *          format (firmware HTTP 400 / 500).
 *
 * @param[in]  device  The device object.
 * @param[in]  path    SD-card-relative path, e.g. "EGO_E0G677200V6_20260915_164720".
 * @param[out] info    Populated on success; info.exists=false when path not found.
 * @param[out] error   Set if the request fails or the path format is invalid.
 */
OB_EXPORT void ob_device_get_sdcard_file_info(ob_device *device, const char *path, ob_device_sdcard_file_info *info, ob_error **error);

/**
 * @brief List the contents of a directory on the device SD card.
 *
 * @details Sends GET /api/fs/list to the device HTTP file service (port 8080).
 *          Pass @p entries as NULL on the first call to obtain the required
 *          buffer size via @p entry_count, then allocate and call again.
 *          The firmware caps the result at 5000 entries; if the actual count
 *          exceeds that limit the result is silently truncated by the firmware.
 *
 * @param[in]     device       The device object.
 * @param[in]     path         SD-card-relative path; NULL or "" for root.
 * @param[in]     recursive    Non-zero to recurse into sub-directories.
 * @param[out]    entries      Caller-allocated buffer; may be NULL (count-only query).
 * @param[in,out] entry_count  Capacity on input (ignored when entries is NULL);
 *                             actual count on output.
 * @param[out]    error        Set if the request fails.
 */
OB_EXPORT void ob_device_get_sdcard_file_list(ob_device *device, const char *path, int recursive, ob_device_sdcard_file_entry *entries,
                                               uint32_t *entry_count, ob_error **error);

/**
 * @brief Download a file from the device SD card, or push it to a remote URL.
 *
 * @details With async=false, this function blocks until the operation finishes.
 *          With async=true, the transfer runs in the background and its result is
 *          reported through @p callback. Multiple concurrent calls are allowed.
 *
 *          OB_SDCARD_DOWNLOAD_TO_LOCAL:
 *            SD card file -> @p destination (local file path on the host machine).
 *            Requires firmware chunk-download support. Resume uses the local
 *            file together with its .obchunks progress sidecar.
 *            Only single files are supported. To download a directory, call
 *            ob_device_get_sdcard_file_list() to enumerate files, then call
 *            this function for each file individually.
 *            @p percent in callback: 0~100.
 *
 *          OB_SDCARD_DOWNLOAD_TO_URL:
 *            Device initiates an HTTP PUT to @p destination (remote URL). Both
 *            http:// and https:// destinations are supported by FileService
 *            firmware with TLS support. HTTPS negotiation is performed on the
 *            device side; availability therefore depends on the device firmware,
 *            network connectivity, and device time being correctly set.
 *            @p percent in callback: real-time percent from firmware.
 *            Network connections use the original SDK limit of two uploads unless
 *            the Device enables firmware queueing. EGONetDevice and WristNetDevice
 *            enable it with firmware >= 1.2.10; EgoPro retains the original limit.
 *            USB EGODevice/WristDevice also enable firmware queueing with firmware >= 1.2.10;
 *            older USB firmware retains two SDK slots. Each call accepts one file and URL.
 *            Provide a callback in both modes: USB firmware-reported failures or
 *            cancellation may be reported only through the callback, even when
 *            async=false and no API error is set.
 *
 * @param[in]  device           The device object.
 * @param[in]  device_path      SD-card-relative path.
 * @param[in]  destination_type OB_SDCARD_DOWNLOAD_TO_LOCAL or OB_SDCARD_DOWNLOAD_TO_URL.
 * @param[in]  destination      Local file path (TO_LOCAL) or remote HTTP/HTTPS URL (TO_URL).
 * @param[in]  callback         Optional progress callback; may be NULL.
 * @param[in]  user_data        Passed as-is to @p callback; may be NULL.
 * @param[in]  async            false = block until complete; true = return immediately, result via callback.
 *                               Multiple concurrent async calls are allowed and operate independently.
 * @param[out] error            Set if the operation cannot be started (invalid params, component unavailable).
 *                               Runtime errors are reported through the callback when async=true.
 */
OB_EXPORT void ob_device_download_sdcard_file(ob_device *device, const char *device_path,
                                               ob_sdcard_download_destination destination_type,
                                               const char *destination,
                                               ob_device_sdcard_download_progress_callback callback,
                                               void *user_data, bool async, ob_error **error);

/**
 * @brief Delete a file or directory from the device SD card.
 *
 * @details Sends POST /api/fs/delete to the device HTTP file service (port 8080).
 *          Directories are deleted recursively on the device side.
 *
 * @param[in]  device  The device object.
 * @param[in]  path    SD-card-relative path to delete.
 * @param[out] error   Set if the request fails or the path does not exist.
 */
OB_EXPORT void ob_device_delete_sdcard_file(ob_device *device, const char *path, ob_error **error);

/**
 * @brief Cancel the active SD-card file-service operation on this device.
 *
 * @details Signals the in-progress ob_device_download_sdcard_file() or any
 *          other SD-card file service call (on another thread) to abort.
 *          The blocked caller receives an error with message "operation cancelled".
 *          Safe to call from any thread; no-op when no operation is running.
 *
 * @param[in]  device  The device object.
 * @param[out] error   Set only on internal failure (component not available).
 */
OB_EXPORT void ob_device_cancel_sdcard_file_operation(ob_device *device, ob_error **error);

/**
 * @brief Monitor pending/uploading tasks and successful tasks retained by firmware.
 * @details Network EGO/Wrist firmware >= 1.2.10 must support GET /api/fs/upload/tasks. USB EGO/Wrist
 *          firmware >= 1.2.10 uses read-only Raw Data property 4074; older USB firmware
 *          is unsupported. No upload is created/cancelled.
 *          One worker per device queries immediately, then waits interval_ms
 *          after each query/callback. Query failures are reported in the callback;
 *          disappearance from a successful list does not establish task success.
 *          DONE records (percent=100) include Base64 MD5 when firmware provides
 *          it and remain available for 10 minutes from completion. Repeated polls
 *          return retained records again; applications can deduplicate by task ID.
 *          All callback data is read-only and valid only during that invocation.
 *          Do not block, throw, or release the device inside the callback.
 *          NULL stops monitoring, ignoring user_data and interval_ms. External
 *          stop/replacement waits for the old callback to finish. Self-stop is
 *          allowed, but replacement from inside the callback is not.
 *          Deleting the registering device handle stops its registration.
 * @param[in] device The device.
 * @param[in] callback Callback, or NULL to stop monitoring.
 * @param[in] user_data Caller context.
 * @param[in] interval_ms Positive wait interval, in milliseconds.
 * @param[out] error Setup/stop error; asynchronous query errors use the callback.
 */
OB_EXPORT void ob_device_set_sdcard_upload_task_list_callback(ob_device *device, ob_sdcard_upload_task_list_callback callback,
                                                              void *user_data, uint32_t interval_ms, ob_error **error);

// ---- end SD-card file service -------------------------------------------

#ifdef __cplusplus
}
#endif
