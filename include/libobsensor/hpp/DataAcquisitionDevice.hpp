// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file DataAcquisitionDevice.hpp
 * @brief Data-acquisition device wrapper for Ego series capabilities.
 *
 * The Ego series (Ego / EgoPro / Wrist) is a wearable multi-camera data
 * acquisition device. It exposes recording, HID and pairing APIs that are not
 * available on traditional depth cameras, so they live in this dedicated
 * @ref ob::DataAcquisitionDevice subclass instead of the base @ref ob::Device.
 */
#pragma once
#include "libobsensor/h/DataAcquisitionDevice.h"
#include "Device.hpp"

#include <array>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ob {

enum class SdcardUploadTaskState { Pending, Uploading, Done };

struct SdcardUploadTaskInfo {
    std::string taskId;
    std::string filePath;
    SdcardUploadTaskState state = SdcardUploadTaskState::Pending;
    int32_t percent = 0;
    std::string md5Base64;  // DONE only; empty if firmware did not provide it.
};

struct SdcardUploadTaskList {
    std::vector<SdcardUploadTaskInfo> tasks;
};

enum class SdcardUploadTaskQueryState { Success, Failed };

struct SdcardUploadTaskListResult {
    SdcardUploadTaskQueryState queryState = SdcardUploadTaskQueryState::Success;
    SdcardUploadTaskList list;
    int32_t queryErrorCode = 0;
    std::string queryErrorMessage;
};

using SdcardUploadTaskListCallback = std::function<void(const SdcardUploadTaskListResult &)>;
using SdcardUploadResult = std::unique_ptr<const ob_sdcard_upload_result, decltype(&ob_device_free_sdcard_upload_result)>;
using SdcardUploadPlan = std::unique_ptr<const ob_sdcard_upload_plan, decltype(&ob_device_free_sdcard_multipart_upload_plan)>;
using SdcardUploadQueryCallback = std::function<void(const ob_sdcard_upload_result *, const ob_error *, bool finalUpdate)>;
using SdcardUploadQuery = std::unique_ptr<ob_sdcard_upload_query, std::function<void(ob_sdcard_upload_query *)>>;

class DataAcquisitionDevice : public Device {
public:
    /**
     * @brief Callback function for device direction key events.
     *
     * @param[in] info Direction key event information.
     */
    typedef std::function<void(const OBDirectionKeyInfomation &info)> DirectionKeyCallback;

    /**
     * @brief Callback function for HID battery information reports.
     *
     * @param[in] info Battery information.
     */
    typedef std::function<void(const OBBatteryInfo &info)> BatteryInfoCallback;

    /**
     * @brief Callback function for Ego HID state reports.
     *
     * @param[in] state Ego device state information.
     */
    typedef std::function<void(const OBEgoStateReport &state)> EgoStateCallback;

    struct EgoRecordingResult {
        OBEgoStateReport         state;
        std::string              recordingDirectory;
        std::vector<std::string> partNames;
        bool                     directoryValid = false;
        bool                     partListValid  = false;
    };

    typedef std::function<void(const EgoRecordingResult &result)> EgoRecordingResultCallback;

    /**
     * @brief Callback function for firmware log export packets.
     */
    typedef std::function<void(const char *fileName, OBFwLogPacketState state, const uint8_t *data, uint32_t dataSize, uint32_t totalFileCount,
                               uint32_t completedFileCount)>
        FirmwareLogPacketCallback;

public:
    /**
     * @brief Wrap an existing device handle as a data-acquisition device.
     */
    explicit DataAcquisitionDevice(ob_device_t *impl) : Device(impl) {}

    /**
     * @brief Adopt an existing base device by moving its ownership.
     */
    explicit DataAcquisitionDevice(Device &&other) noexcept : Device(std::move(other)) {}

    DataAcquisitionDevice(const DataAcquisitionDevice &)            = delete;
    DataAcquisitionDevice &operator=(const DataAcquisitionDevice &) = delete;

    ~DataAcquisitionDevice() noexcept override {
        stopSdcardUploadTaskListNoThrow();
        stopFirmwareLogExportNoThrow();
        if(impl_) {
        }
    }

    /**
     * @brief Adopt an already-created device as a data-acquisition device.
     *
     * Ownership of the underlying device handle is transferred to the returned
     * DataAcquisitionDevice, and the supplied @p device is left in a moved-from state.
     *
     * @note Only use this for Ego-series devices (Ego / EgoPro / Wrist).
     */
    static std::shared_ptr<DataAcquisitionDevice> fromDevice(std::shared_ptr<Device> device) {
        return std::make_shared<DataAcquisitionDevice>(std::move(*device));
    }

    /**
     * @brief Synchronize the device clock with an external time source.
     *
     * The time is sent through @ref OB_STRUCT_DEVICE_TIME. Its unit is
     * microseconds. This API is intended for Ego-series devices configured as
     * a synchronization secondary for an external master, such as a motion
     * capture system.
     *
     * @param[in] externalTimeUs External master time in microseconds.
     */
    void syncDeviceExternalTime(uint64_t externalTimeUs) const {
        ob_error *error = nullptr;
        ob_device_sync_external_time(impl_, externalTimeUs, &error);
        Error::handle(&error);
    }

    /**
     * @brief Play a WAV audio file through the EGO device speaker.
     *
     * WAV format requirements:
     *   - Encoding:     PCM (uncompressed, format tag 1)
     *   - Channels:     Mono (1 channel)
     *   - Bit depth:    16-bit little-endian
     *   - Sample rate:  16000 Hz
     *
     * This call blocks until playback finishes or stopAudioPlayback() is called from another thread.
     * Multiple consecutive calls are supported without calling stop in between; the output session
     * remains enabled across calls and is only closed when stopAudioPlayback() is called.
     */
    void playAudioFile(const std::string &filePath) const {
        ob_error *error = nullptr;
        ob_device_play_audio_file(impl_, filePath.c_str(), &error);
        Error::handle(&error);
    }

    /** @brief Stop the active EGO audio playback and close its output session. */
    void stopAudioPlayback() const {
        ob_error *error = nullptr;
        ob_device_stop_audio_playback(impl_, &error);
        Error::handle(&error);
    }

    // ── SD-card file service ───────────────────────────────────────────────

    bool isSdcardMultipartUploadSupported() const {
        ob_error *error = nullptr;
        const auto supported = ob_device_is_sdcard_multipart_upload_supported(impl_, &error);
        Error::handle(&error);
        return supported;
    }

    /** Return the unsigned multipart byte ranges for a nonempty file on the device SD card. */
    SdcardUploadPlan getSdcardMultipartUploadPlan(const std::string &path) const {
        ob_error *error = nullptr;
        SdcardUploadPlan plan(ob_device_get_sdcard_multipart_upload_plan(impl_, path.c_str(), &error), &ob_device_free_sdcard_multipart_upload_plan);
        Error::handle(&error);
        return plan;
    }

    /** Submit all signed parts and return when the device accepts the complete plan. */
    SdcardUploadResult submitSdcardUploadBatch(const std::string &uploadOrderId, const std::string &path, uint64_t fileSize,
                                               const ob_sdcard_upload_signed_part *parts, uint32_t partCount) const {
        ob_error *error = nullptr;
        SdcardUploadResult result(ob_device_submit_sdcard_upload_batch(impl_, uploadOrderId.c_str(), path.c_str(), fileSize,
                                                                     parts, partCount, &error), &ob_device_free_sdcard_upload_result);
        Error::handle(&error);
        return result;
    }

    /** Start a summary subscription or query one page. Keep the returned handle to keep querying. */
    SdcardUploadQuery querySdcardMultipartUpload(const std::string &uploadOrderId, SdcardUploadQueryCallback callback,
                                       const ob_sdcard_upload_query_options *options = nullptr) const {
        if(!callback) {
            throw std::invalid_argument("SD-card upload query requires a callback");
        }
        struct CallbackState : std::enable_shared_from_this<CallbackState> {
            explicit CallbackState(SdcardUploadQueryCallback cb) : callback(std::move(cb)) {}
            SdcardUploadQueryCallback callback;
        };
        auto state = std::make_shared<CallbackState>(std::move(callback));
        SdcardUploadQuery query(nullptr, [state](ob_sdcard_upload_query *handle) mutable {
            ob_device_stop_sdcard_multipart_upload_query(handle);
            state.reset();
        });
        const auto bridge = [](const ob_sdcard_upload_result *result, const ob_error *queryError, bool finalUpdate, void *userData) {
            const auto active = static_cast<CallbackState *>(userData)->shared_from_this();
            if(finalUpdate) {
                auto finalCallback = std::move(active->callback);
                finalCallback(result, queryError, true);
            }
            else {
                try {
                    active->callback(result, queryError, false);
                }
                catch(...) {
                    active->callback = nullptr;
                    throw;
                }
            }
        };
        ob_error *error = nullptr;
        query.reset(ob_device_query_sdcard_multipart_upload(impl_, uploadOrderId.c_str(), options, bridge, state.get(), &error));
        Error::handle(&error);
        return query;
    }

    /** Stop device-side upload for this order. */
    SdcardUploadResult cancelSdcardMultipartUpload(const std::string &uploadOrderId) const {
        ob_error *error = nullptr;
        SdcardUploadResult result(ob_device_cancel_sdcard_multipart_upload(impl_, uploadOrderId.c_str(), &error), &ob_device_free_sdcard_upload_result);
        Error::handle(&error);
        return result;
    }

    /**
     * @brief Query whether a path exists on the device SD card.
     *
     * If the path does not exist the returned info.exists is false and no
     * exception is thrown.  An exception is thrown only on communication
     * failures or an invalid path format.
     *
     * @param[in] path SD-card-relative path, e.g. "EGO_E0G677200V6_20260915_164720".
     * @return File/directory metadata.
     */
    ob_device_sdcard_file_info getSdcardFileInfo(const std::string &path) const {
        ob_device_sdcard_file_info info{};
        ob_error                  *error = nullptr;
        ob_device_get_sdcard_file_info(impl_, path.c_str(), &info, &error);
        Error::handle(&error);
        return info;
    }

    /**
     * @brief List the contents of a directory on the device SD card.
     *
     * @param[in] path      SD-card-relative path; empty string for the root.
     * @param[in] recursive Non-zero to recurse into sub-directories.
     * @return List of entries; firmware caps the result at 5000 entries.
     */
    std::vector<ob_device_sdcard_file_entry> getSdcardFileList(const std::string &path, bool recursive = false) const {
        ob_error   *error   = nullptr;
        uint32_t    count   = 0;
        const char *pathArg = path.empty() ? nullptr : path.c_str();
        ob_device_get_sdcard_file_list(impl_, pathArg, recursive ? 1 : 0, nullptr, &count, &error);
        Error::handle(&error);

        std::vector<ob_device_sdcard_file_entry> entries(count);
        if(count > 0) {
            ob_device_get_sdcard_file_list(impl_, pathArg, recursive ? 1 : 0, entries.data(), &count, &error);
            Error::handle(&error);
            entries.resize(count);
        }
        return entries;
    }

    /**
     * @brief Download a single SD-card file to the host, or upload it to a URL.
     *
     * Network uploads retain the original two SDK slots unless the Device enables
     * firmware queueing (EGO/Wrist network or USB firmware >= 1.2.10). EgoPro and
     * older USB firmware retain their original two-slot behavior. Enumerate a directory
     * and call this method for each file to upload its contents.
     *
     * @param[in] devicePath      SD-card-relative path.
     * @param[in] destinationType OB_SDCARD_DOWNLOAD_TO_LOCAL or OB_SDCARD_DOWNLOAD_TO_URL.
     * @param[in] destination     Local file path (TO_LOCAL) or remote HTTP/HTTPS URL (TO_URL).
     *                              HTTPS is established by the device and requires FileService
     *                              firmware with TLS support and a correctly set device time.
     * @param[in] callback        Optional progress callback; may be nullptr.
     * @param[in] userData        Passed as-is to the callback; may be nullptr.
     * @param[in] async           false (default) blocks until the task finishes;
     *                            true runs the transfer in the background.
     *                            Check the terminal callback in both modes;
     *                            USB firmware-reported failures may not throw.
     */
    void downloadSdcardFile(const std::string &devicePath, ob_sdcard_download_destination destinationType,
                            const std::string &destination,
                            ob_device_sdcard_download_progress_callback callback = nullptr,
                            void *userData = nullptr, bool async = false) const {
        ob_error *error = nullptr;
        ob_device_download_sdcard_file(impl_, devicePath.c_str(), destinationType, destination.c_str(),
                                       callback, userData, async, &error);
        Error::handle(&error);
    }

    /**
     * @brief Set the pending/uploading/retained-done list callback.
     * @details Queries immediately, then waits intervalMs after each cycle.
     *          nullptr stops monitoring without cancelling uploads. Query errors
     *          and successful empty lists are distinct. Missing tasks do not
     *          imply completion/failure. DONE records include Base64 MD5 when
     *          provided and are retained by firmware for 10 minutes after completion.
     *          Callback data is valid during invocation; copy it to retain it.
     *          Callbacks run on an SDK worker, not a UI thread. Do not release
     *          the device or replace this callback from inside the callback;
     *          stopping it from inside is allowed. Serialize setter calls from
     *          application threads. External stop/replacement waits for old work.
     */
    void setSdcardUploadTaskListCallback(SdcardUploadTaskListCallback callback, uint32_t intervalMs = 1000) {
        if(callback && intervalMs == 0) throw std::invalid_argument("Upload-task list interval must be positive");
        if(callback && activeTaskListCallbackDevice() == this) {
            throw std::logic_error("Cannot replace the upload-task list callback from inside its callback");
        }
        auto next = callback ? std::make_shared<SdcardUploadTaskListCallback>(std::move(callback)) : nullptr;
        ob_error *error = nullptr;
        // Stop/join before replacing callback storage. The bridge takes its own
        // shared reference, so self-stop cannot destroy the running callable.
        ob_device_set_sdcard_upload_task_list_callback(impl_, nullptr, nullptr, 0, &error);
        Error::handle(&error);
        std::atomic_store(&sdcardUploadTaskListCallback_, next);
        if(!next) return;
        try {
            ob_device_set_sdcard_upload_task_list_callback(impl_, &DataAcquisitionDevice::sdcardUploadTaskListCallbackBridge,
                                                          this, intervalMs, &error);
            Error::handle(&error);
        }
        catch(...) {
            std::atomic_store(&sdcardUploadTaskListCallback_, std::shared_ptr<SdcardUploadTaskListCallback>());
            throw;
        }
    }

    /**
     * @brief Delete a file or directory from the device SD card.
     *
     * @param[in] path SD-card-relative path to delete.
     */
    void deleteSdcardFile(const std::string &path) const {
        ob_error *error = nullptr;
        ob_device_delete_sdcard_file(impl_, path.c_str(), &error);
        Error::handle(&error);
    }

    /**
     * @brief Cancel the active SD-card file-service operation.
     *
     * Safe to call from any thread. The blocked downloadSdcardFile() (or
     * other SD-card call) will throw an ob::Error with message
     * "operation cancelled". Has no effect when no operation is running.
     */
    void cancelSdcardFileOperation() const noexcept {
        ob_error *error = nullptr;
        ob_device_cancel_sdcard_file_operation(impl_, &error);
        Error::handle(&error, false);  // false = do not rethrow; best-effort cancel
    }

    // ── end SD-card file service ───────────────────────────────────────────

    /**
     * @brief Set the EGO speaker playback volume in dB.
     *
     * @note The valid range is device/firmware-specific and can be obtained
     *       from @ref getIntPropertyRange using
     *       @ref OB_PROP_DEVICE_AUDIO_OUTPUT_VOLUME_INT.
     */
    void setAudioPlaybackVolume(int32_t volume) const {
        setIntProperty(OB_PROP_DEVICE_AUDIO_OUTPUT_VOLUME_INT, volume);
    }

    /**
     * @brief Set the audio recording switch for device firmware and host-side recording.
     *
     * @details Controls audio in device-side recordings. For host-side recording,
     * the host application must read this switch and omit audio from its local
     * recording when the value is false. Configure before starting recording.
     *
     * @param[in] enabled True to enable audio recording; false to disable it.
     */
    void setFwRecordingAudioEnabled(bool enabled) const {
        ob_error *error = nullptr;
        ob_device_set_fw_recording_audio_enabled(impl_, enabled, &error);
        Error::handle(&error);
    }

    /**
     * @brief Get the audio recording switch for device firmware and host-side recording.
     *
     * @return True if audio recording is enabled; false if disabled. Host applications
     * must omit audio from their local recordings when the returned value is false.
     */
    bool isFwRecordingAudioEnabled() const {
        ob_error *error = nullptr;
        const auto enabled = ob_device_get_fw_recording_audio_enabled(impl_, &error);
        Error::handle(&error);
        return enabled;
    }

    /**
     * @brief Set the depth recording switch for device firmware and host-side recording.
     *
     * @details Controls depth data in device-side recordings. Configure before starting recording.
     *
     * @param[in] enabled True to enable depth recording; false to disable it.
     */
    void setFwRecordingDepthEnabled(bool enabled) const {
        ob_error *error = nullptr;
        ob_device_set_fw_recording_depth_enabled(impl_, enabled, &error);
        Error::handle(&error);
    }

    /**
     * @brief Get the depth recording switch for device firmware and host-side recording.
     *
     * @return True if depth recording is enabled; false if disabled.
     */
    bool isFwRecordingDepthEnabled() const {
        ob_error *error = nullptr;
        const auto enabled = ob_device_get_fw_recording_depth_enabled(impl_, &error);
        Error::handle(&error);
        return enabled;
    }

    /**
     * @brief Set the directory used for firmware SD-card recordings.
     *
     * @param[in] directory UTF-8 Linux-style directory path.
     * @throw ob::Error if the directory is invalid, firmware recording is active, or the device rejects the setting.
     */
    void setFwRecordingDirectory(const std::string &directory) const {
        setStructuredData(OB_STRUCT_FW_RECORDING_DIRECTORY, reinterpret_cast<const uint8_t *>(directory.data()),
                          static_cast<uint32_t>(directory.size()));
    }

    /**
     * @brief Get the directory currently used for firmware SD-card recordings.
     *
     * @return UTF-8 Linux-style directory path.
     */
    std::string getFwRecordingDirectory() const {
        std::array<uint8_t, OB_PATH_MAX> buffer{};
        uint32_t                          dataSize = 0;
        getStructuredData(OB_STRUCT_FW_RECORDING_DIRECTORY, buffer.data(), &dataSize);
        return std::string(reinterpret_cast<const char *>(buffer.data()), dataSize);
    }

    /**
     * @brief Set the file name used for firmware SD-card recordings.
     *
     * @param[in] fileName UTF-8 file name.
     * @throw ob::Error if the file name is invalid, firmware recording is active, or the device rejects the setting.
     */
    void setFwRecordingFileName(const std::string &fileName) const {
        setStructuredData(OB_STRUCT_FW_RECORDING_FILE_NAME, reinterpret_cast<const uint8_t *>(fileName.data()),
                          static_cast<uint32_t>(fileName.size()));
    }

    /**
     * @brief Get the file name currently used for firmware SD-card recordings.
     *
     * @return UTF-8 file name.
     */
    std::string getFwRecordingFileName() const {
        std::array<uint8_t, OB_PATH_MAX> buffer{};
        uint32_t                          dataSize = 0;
        getStructuredData(OB_STRUCT_FW_RECORDING_FILE_NAME, buffer.data(), &dataSize);
        return std::string(reinterpret_cast<const char *>(buffer.data()), dataSize);
    }

    void setSDCardRecordingEncryptionEnabled(bool enabled) const {
        ob_error *error = nullptr;
        ob_device_set_sd_card_recording_encryption_enabled(impl_, enabled, &error);
        Error::handle(&error);
    }

    bool isSDCardRecordingEncryptionEnabled() const {
        ob_error *error = nullptr;
        const auto enabled = ob_device_get_sd_card_recording_encryption_enabled(impl_, &error);
        Error::handle(&error);
        return enabled;
    }

    /**
     * @brief Set whether button-triggered recordings use the configured recording directory.
     *
     * @details When enabled, the button uses the same effective directory configured for
     *          firmware recordings. When no custom directory is configured, the device
     *          default directory is used.
     */
    void setButtonRecordingUseConfigDir(bool enabled) const {
        ob_error *error = nullptr;
        ob_device_set_button_recording_use_config_dir(impl_, enabled, &error);
        Error::handle(&error);
    }

    /** @brief Return whether button-triggered recordings use the configured recording directory. */
    bool isButtonRecordingUseConfigDir() const {
        ob_error *error = nullptr;
        const auto enabled = ob_device_get_button_recording_use_config_dir(impl_, &error);
        Error::handle(&error);
        return enabled;
    }

    void triggerSDCardImageCapture() const {
        ob_error *error = nullptr;
        ob_device_trigger_sd_card_image_capture(impl_, &error);
        Error::handle(&error);
    }

    void triggerRecordingTaskMarker() const {
        ob_error *error = nullptr;
        ob_device_trigger_recording_task_marker(impl_, &error);
        Error::handle(&error);
    }

    void setSDCardRecordingEncryptionPublicKey(const std::string &publicKeyPem) const {
        ob_error *error = nullptr;
        ob_device_set_sd_card_recording_encryption_public_key(impl_, publicKeyPem.data(), static_cast<uint32_t>(publicKeyPem.size()), &error);
        Error::handle(&error);
    }

    std::string getSDCardRecordingEncryptionPublicKey() const {
        ob_error *error = nullptr;
        uint32_t  size  = 0;
        ob_device_get_sd_card_recording_encryption_public_key(impl_, nullptr, &size, &error);
        Error::handle(&error);

        std::string publicKeyPem(size, '\0');
        ob_device_get_sd_card_recording_encryption_public_key(impl_, &publicKeyPem[0], &size, &error);
        Error::handle(&error);
        publicKeyPem.resize(size);
        return publicKeyPem;
    }

    /**
     * @brief Query the device-side result for a recording session.
     *
     * @param[in] recordingTaskDirectory UTF-8 recording task directory supplied when the session was created.
     * @return The current device-side recording session result. recordingDuration is in seconds.
     */
    OBRecordingSessionResult getRecordingSessionResult(const std::string &recordingTaskDirectory) const {
        if(recordingTaskDirectory.find('\0') != std::string::npos) {
            throw std::invalid_argument("recording task directory must not contain embedded null characters");
        }

        OBRecordingSessionResult result{};
        ob_error                *error = nullptr;
        ob_device_get_recording_session_result(impl_, recordingTaskDirectory.c_str(), &result, &error);
        Error::handle(&error);
        return result;
    }

    /**
     * @brief Set the persistent user-defined device name.
     */
    void setDeviceUserName(const std::string &name) const {
        ob_error *error = nullptr;
        ob_device_set_device_user_name(impl_, name.c_str(), &error);
        Error::handle(&error);
    }

    /**
     * @brief Get the persistent user-defined device name.
     */
    std::string getDeviceUserName() const {
        std::array<char, 33> name{};
        ob_error            *error = nullptr;
        const auto length = ob_device_get_device_user_name(impl_, name.data(), static_cast<uint32_t>(name.size()), &error);
        Error::handle(&error);
        return std::string(name.data(), length);
    }

    /** @brief Set the NTP server IPv4 or IPv6 address. */
    void setNtpServerIp(const std::string &ip) const {
        if(ip.find('\0') != std::string::npos) {
            throw std::invalid_argument("NTP server IP must not contain embedded null characters");
        }

        ob_error *error = nullptr;
        ob_device_set_ntp_server_ip(impl_, ip.c_str(), &error);
        Error::handle(&error);
    }

    /** @brief Get the configured NTP server IPv4 or IPv6 address. */
    std::string getNtpServerIp() const {
        std::array<char, 46> ip{};
        ob_error            *error  = nullptr;
        const auto           length = ob_device_get_ntp_server_ip(impl_, ip.data(), static_cast<uint32_t>(ip.size()), &error);
        Error::handle(&error);
        return std::string(ip.data(), length);
    }

    /** @brief Set the NTP synchronization interval in seconds. */
    void setNtpSyncIntervalSec(int32_t intervalSec) const {
        ob_error *error = nullptr;
        ob_device_set_ntp_sync_interval_sec(impl_, intervalSec, &error);
        Error::handle(&error);
    }

    /** @brief Get the configured NTP synchronization interval in seconds. */
    int32_t getNtpSyncIntervalSec() const {
        ob_error  *error      = nullptr;
        const auto intervalSec = ob_device_get_ntp_sync_interval_sec(impl_, &error);
        Error::handle(&error);
        return intervalSec;
    }

    /** @brief Set the device time synchronization mode. */
    void setTimeSyncMode(OBTimeSyncMode mode) const {
        ob_error *error = nullptr;
        ob_device_set_time_sync_mode(impl_, mode, &error);
        Error::handle(&error);
    }

    /** @brief Read the configured time synchronization mode. */
    OBTimeSyncMode getTimeSyncMode() const {
        ob_error      *error = nullptr;
        OBTimeSyncMode mode{};
        ob_device_get_time_sync_mode(impl_, &mode, &error);
        Error::handle(&error);
        return mode;
    }

    /** @brief Schedule exposure at a future absolute UTC time in Unix epoch microseconds. */
    void setScheduledExposureTime(uint64_t exposureTimeUs) const {
        ob_error *error = nullptr;
        ob_device_set_scheduled_exposure_time(impl_, exposureTimeUs, &error);
        Error::handle(&error);
    }

    /** @brief Schedule an I-frame request at a future absolute UTC time. */
    void setScheduledIFrameRequestTime(uint64_t requestTimeUs) const {
        ob_error *error = nullptr;
        ob_device_set_scheduled_i_frame_request_time(impl_, requestTimeUs, &error);
        Error::handle(&error);
    }

    /** @brief Read the UTC-to-TSF offset for the current configuration. */
    OBUtcTsfAnchor getUtcTsfAnchor() const {
        ob_error      *error = nullptr;
        OBUtcTsfAnchor anchor{};
        ob_device_get_utc_tsf_anchor(impl_, &anchor, &error);
        Error::handle(&error);
        return anchor;
    }

    /**
     * @brief Get the device model type.
     */
    std::string getDeviceModelType() const {
        std::array<char, 32> modelType{};
        ob_error            *error = nullptr;
        const auto length = ob_device_get_device_model_type(impl_, modelType.data(), static_cast<uint32_t>(modelType.size()), &error);
        Error::handle(&error);
        return std::string(modelType.data(), length);
    }

    /**
     * @brief Get the parsed Bluetooth pairing information.
     *
     * @details Bluetooth names are not null terminated. Use paired_device_count and
     * each paired device's name_length to access the valid records and bytes.
     */
    OBBluetoothPairingInfo getBluetoothPairingInfo() const {
        OBBluetoothPairingInfo info{};
        ob_error        *error = nullptr;
        ob_device_get_bluetooth_pairing_info(impl_, &info, &error);
        Error::handle(&error);
        return info;
    }

    /**
     * @brief Clear all Bluetooth pairing records stored by the device.
     */
    void clearBluetoothPairing() const {
        ob_error *error = nullptr;
        ob_device_clear_bluetooth_pairing(impl_, &error);
        Error::handle(&error);
    }

    /**
     * @brief Set the Wi-Fi name and password on this Ego-series device.
     */
    void setWifiConfig(const OBWifiConfig &config) const {
        ob_error *error = nullptr;
        ob_device_set_wifi_config(impl_, &config, &error);
        Error::handle(&error);
    }

    /**
     * @brief Get the Wi-Fi name and password from this Ego-series device.
     */
    OBWifiConfig getWifiConfig() const {
        OBWifiConfig config{};
        ob_error    *error = nullptr;
        ob_device_get_wifi_config(impl_, &config, &error);
        Error::handle(&error);
        return config;
    }

    /** @brief Enable or disable the device-side Wi-Fi function. */
    void setWifiEnabled(bool enabled) const {
        ob_error *error = nullptr;
        ob_device_set_wifi_enabled(impl_, enabled, &error);
        Error::handle(&error);
    }

    /** @brief Get whether the device-side Wi-Fi function is enabled. */
    bool isWifiEnabled() const {
        ob_error *error = nullptr;
        const auto enabled = ob_device_is_wifi_enabled(impl_, &error);
        Error::handle(&error);
        return enabled;
    }

    /**
     * @brief Start exporting firmware log files.
     *
     * @param[in] callback Callback to receive each log file packet.
     */
    void startFirmwareLogExport(FirmwareLogPacketCallback callback) {
        ob_error *error = nullptr;
        firmwareLogCallback_ = std::move(callback);
        ob_device_start_firmware_log_export(impl_, &DataAcquisitionDevice::firmwareLogCallbackBridge, this, &error);
        try {
            Error::handle(&error);
        }
        catch(...) {
            firmwareLogCallback_ = nullptr;
            throw;
        }
    }

    /**
     * @brief Stop exporting firmware log files.
     */
    void stopFirmwareLogExport() {
        ob_error *error = nullptr;
        ob_device_stop_firmware_log_export(impl_, &error);
        firmwareLogCallback_ = nullptr;
        Error::handle(&error);
    }

    /**
     * @brief Get firmware recording profile list saved on the device.
     *
     * @return std::vector<OBFwRecordStreamProfile> Firmware recording profile list
     */
    std::vector<OBFwRecordStreamProfile> getFwRecordProfileList() const {
        ob_error *error = nullptr;
        uint32_t  count = 0;
        ob_device_get_fw_record_profile_list(impl_, nullptr, &count, &error);
        Error::handle(&error);

        std::vector<OBFwRecordStreamProfile> profiles(count);
        if(count > 0) {
            ob_device_get_fw_record_profile_list(impl_, profiles.data(), &count, &error);
            Error::handle(&error);
            profiles.resize(count);
        }
        return profiles;
    }

    /**
     * @brief Set firmware recording profile list used by device-side recording.
     *
     * @param[in] profiles Firmware recording profile list
     */
    void setFwRecordProfileList(const std::vector<OBFwRecordStreamProfile> &profiles) const {
        ob_error *error = nullptr;
        ob_device_set_fw_record_profile_list(impl_, profiles.data(), static_cast<uint32_t>(profiles.size()), &error);
        Error::handle(&error);
    }

    /**
     * @brief Set custom device metadata from a JSON file.
     *
     * The SDK parses and compactly serializes the JSON before sending it to
     * the device. The serialized JSON must not exceed 1000 bytes.
     */
    void setCustomMetadataFromJsonFile(const std::string &jsonFilePath) const {
        ob_error *error = nullptr;
        ob_device_set_custom_metadata_from_json_file(impl_, jsonFilePath.c_str(), &error);
        Error::handle(&error);
    }

    /**
     * @brief Get the custom MCAP topic list used by firmware SD-card recording.
     *
     * @return A snapshot of MCAP topic-type to custom-topic mappings configured in firmware.
     */
    std::vector<OBFwRecordingMcapTopic> getFwRecordMcapTopicList() const {
        ob_error *error = nullptr;
        uint32_t  count = 0;
        ob_device_get_fw_record_mcap_topic_list(impl_, nullptr, &count, &error);
        Error::handle(&error);

        std::vector<OBFwRecordingMcapTopic> topics(count);
        if(count > 0) {
            ob_device_get_fw_record_mcap_topic_list(impl_, topics.data(), &count, &error);
            Error::handle(&error);
            topics.resize(count);
        }
        return topics;
    }

    /**
     * @brief Get the part directory names of the most recent firmware recording result.
     */
    std::vector<std::string> getFwRecordingPartList() const {
        ob_error *error = nullptr;
        uint32_t  count = 0;
        ob_device_get_fw_recording_part_list(impl_, nullptr, &count, &error);
        Error::handle(&error);

        std::vector<OBFwRecordingPartEntry> entries(count);
        if(count > 0) {
            ob_device_get_fw_recording_part_list(impl_, entries.data(), &count, &error);
            Error::handle(&error);
            entries.resize(count);
        }

        std::vector<std::string> names;
        names.reserve(entries.size());
        for(const auto &entry : entries) {
            size_t length = 0;
            while(length < sizeof(entry.name) && entry.name[length] != '\0') {
                ++length;
            }
            names.emplace_back(entry.name, length);
        }
        return names;
    }

    /**
     * @brief Replace the custom MCAP topic list used by firmware SD-card recording.
     *
     * @param[in] topics Complete MCAP topic-type to custom-topic mapping. An empty vector clears the list.
     */
    void setFwRecordMcapTopicList(const std::vector<OBFwRecordingMcapTopic> &topics) const {
        if(topics.size() > static_cast<size_t>((std::numeric_limits<int32_t>::max)()) / sizeof(OBFwRecordingMcapTopic)) {
            throw std::length_error("MCAP topic list is too large for the device protocol");
        }
        ob_error *error = nullptr;
        ob_device_set_fw_record_mcap_topic_list(impl_, topics.data(), static_cast<uint32_t>(topics.size()), &error);
        Error::handle(&error);
    }

    /**
     * @brief Set the direction key callback.
     *
     * @param[in] callback The callback function that is triggered when a HID key event is received.
     */
    void setDirectionKeyCallback(DirectionKeyCallback callback) {
        if(!callback) {
            clearDirectionKeyCallback();
            return;
        }

        ob_error *error       = nullptr;
        directionKeyCallback_ = callback;
        ob_device_set_direction_key_callback(impl_, &DataAcquisitionDevice::directionKeyCallbackBridge, this, &error);
        Error::handle(&error);
    }

    /**
     * @brief Clear the direction key callback.
     */
    void clearDirectionKeyCallback() {
        ob_error *error = nullptr;
        ob_device_clear_direction_key_callback(impl_, &error);
        Error::handle(&error);
        directionKeyCallback_ = nullptr;
    }

    /**
     * @brief Set the HID battery-information callback.
     *
     * @param[in] callback The callback function that is triggered when a HID battery report is received.
     */
    void setBatteryInfoCallback(BatteryInfoCallback callback) {
        if(!callback) {
            clearBatteryInfoCallback();
            return;
        }

        ob_error *error      = nullptr;
        batteryInfoCallback_ = callback;
        try {
            ob_device_set_battery_info_callback(impl_, &DataAcquisitionDevice::batteryInfoCallbackBridge, this, &error);
            Error::handle(&error);
        }
        catch(...) {
            batteryInfoCallback_ = nullptr;
            throw;
        }
    }

    /**
     * @brief Clear the HID battery-information callback.
     */
    void clearBatteryInfoCallback() {
        ob_error *error = nullptr;
        ob_device_clear_battery_info_callback(impl_, &error);
        Error::handle(&error);
        batteryInfoCallback_ = nullptr;
    }

    /**
     * @brief Set the Ego device state callback.
     *
     * @param[in] callback The callback function that is triggered when an Ego HID state report is received.
     */
    void setEgoStateCallback(EgoStateCallback callback) {
        if(!callback) {
            clearEgoStateCallback();
            return;
        }

        ob_error *error    = nullptr;
        egoStateCallback_ = callback;
        ob_device_set_ego_state_callback(impl_, &DataAcquisitionDevice::egoStateCallbackBridge, this, &error);
        Error::handle(&error);
    }

    /**
     * @brief Clear the Ego device state callback.
     */
    void clearEgoStateCallback() {
        ob_error *error = nullptr;
        ob_device_clear_ego_state_callback(impl_, &error);
        Error::handle(&error);
        egoStateCallback_ = nullptr;
    }

    /**
     * @brief Read the current Ego device state directly from the device.
     *
     * @return The same state report type delivered to an Ego state callback.
     */
    OBEgoStateReport getEgoState() const {
        OBEgoStateReport state{};
        ob_error        *error = nullptr;
        ob_device_get_ego_state(impl_, &state, &error);
        Error::handle(&error);
        return state;
    }

    /**
     * @brief Set the callback invoked when a firmware recording result is ready.
     */
    void setEgoRecordingResultCallback(EgoRecordingResultCallback callback) {
        if(!callback) {
            clearEgoRecordingResultCallback();
            return;
        }

        ob_error *error                = nullptr;
        egoRecordingResultCallback_ = std::move(callback);
        ob_device_set_ego_recording_result_callback(impl_, &DataAcquisitionDevice::egoRecordingResultCallbackBridge, this, &error);
        try {
            Error::handle(&error);
        }
        catch(...) {
            egoRecordingResultCallback_ = nullptr;
            throw;
        }
    }

    /**
     * @brief Clear the firmware recording result callback.
     */
    void clearEgoRecordingResultCallback() {
        ob_error *error = nullptr;
        ob_device_clear_ego_recording_result_callback(impl_, &error);
        egoRecordingResultCallback_ = nullptr;
        Error::handle(&error);
    }

private:
    std::shared_ptr<SdcardUploadTaskListCallback> sdcardUploadTaskListCallback_;

    static const DataAcquisitionDevice *&activeTaskListCallbackDevice() {
        static thread_local const DataAcquisitionDevice *device = nullptr;
        return device;
    }
    DirectionKeyCallback       directionKeyCallback_;
    BatteryInfoCallback        batteryInfoCallback_;
    EgoStateCallback           egoStateCallback_;
    EgoRecordingResultCallback egoRecordingResultCallback_;
    FirmwareLogPacketCallback  firmwareLogCallback_;

    void stopSdcardUploadTaskListNoThrow() noexcept {
        if(impl_) {
            ob_error *error = nullptr;
            ob_device_set_sdcard_upload_task_list_callback(impl_, nullptr, nullptr, 0, &error);
            Error::handle(&error, false);
        }
        std::atomic_store(&sdcardUploadTaskListCallback_, std::shared_ptr<SdcardUploadTaskListCallback>());
    }

    static void sdcardUploadTaskListCallbackBridge(const ob_sdcard_upload_task_list_result *result, void *userData) {
        auto device = static_cast<DataAcquisitionDevice *>(userData);
        if(!device || !result) return;
        const auto callback = std::atomic_load(&device->sdcardUploadTaskListCallback_);
        if(!callback) return;
        SdcardUploadTaskListResult value;
        value.queryState = result->query_success ? SdcardUploadTaskQueryState::Success : SdcardUploadTaskQueryState::Failed;
        value.queryErrorCode = result->query_error_code;
        value.queryErrorMessage = result->query_error_message ? result->query_error_message : "";
        if(result->query_success && result->tasks) {
            value.list.tasks.reserve(result->task_count);
            for(uint32_t i = 0; i < result->task_count; ++i) {
                const auto &entry = result->tasks[i];
                SdcardUploadTaskInfo task;
                task.taskId = entry.task_id ? entry.task_id : "";
                task.filePath = entry.file_path ? entry.file_path : "";
                switch(entry.state) {
                case OB_SDCARD_UPLOAD_TASK_PENDING: task.state = SdcardUploadTaskState::Pending; break;
                case OB_SDCARD_UPLOAD_TASK_UPLOADING: task.state = SdcardUploadTaskState::Uploading; break;
                case OB_SDCARD_UPLOAD_TASK_DONE: task.state = SdcardUploadTaskState::Done; break;
                default: throw std::runtime_error("Unexpected upload-task list state");
                }
                task.percent = entry.percent;
                task.md5Base64 = entry.md5_base64 ? entry.md5_base64 : "";
                value.list.tasks.push_back(std::move(task));
            }
        }
        const auto previous = activeTaskListCallbackDevice();
        activeTaskListCallbackDevice() = device;
        try {
            (*callback)(value);
        }
        catch(...) {
            activeTaskListCallbackDevice() = previous;
            throw;
        }
        activeTaskListCallbackDevice() = previous;
    }

    void stopFirmwareLogExportNoThrow() noexcept {
        if(!impl_) {
            firmwareLogCallback_ = nullptr;
            return;
        }

        ob_error *error = nullptr;
        ob_device_stop_firmware_log_export(impl_, &error);
        firmwareLogCallback_ = nullptr;
        Error::handle(&error, false);
    }

    static void directionKeyCallbackBridge(const OBDirectionKeyInfomation *info, void *userData) {
        auto device = static_cast<DataAcquisitionDevice *>(userData);
        if(device && device->directionKeyCallback_ && info) {
            device->directionKeyCallback_(*info);
        }
    }

    static void batteryInfoCallbackBridge(const OBBatteryInfo *info, void *userData) {
        auto device = static_cast<DataAcquisitionDevice *>(userData);
        if(device && device->batteryInfoCallback_ && info) {
            device->batteryInfoCallback_(*info);
        }
    }

    static void egoStateCallbackBridge(const OBEgoStateReport *state, void *userData) {
        auto device = static_cast<DataAcquisitionDevice *>(userData);
        if(device && device->egoStateCallback_ && state) {
            device->egoStateCallback_(*state);
        }
    }

    static void egoRecordingResultCallbackBridge(const OBEgoRecordingResult *result, void *userData) {
        auto device = static_cast<DataAcquisitionDevice *>(userData);
        if(!device || !device->egoRecordingResultCallback_ || !result) {
            return;
        }

        EgoRecordingResult cppResult{};
        cppResult.state          = result->state;
        cppResult.directoryValid = result->directory_valid;
        cppResult.partListValid  = result->part_list_valid;
        if(result->directory_valid && result->recording_directory) {
            cppResult.recordingDirectory.assign(result->recording_directory, result->directory_size);
        }
        if(result->part_list_valid && result->part_names) {
            cppResult.partNames.reserve(result->part_count);
            for(uint32_t index = 0; index < result->part_count; ++index) {
                cppResult.partNames.emplace_back(result->part_names[index]);
            }
        }
        device->egoRecordingResultCallback_(cppResult);
    }

    static void firmwareLogCallbackBridge(const char *fileName, ob_fw_log_packet_state state, const uint8_t *data, uint32_t dataSize,
                                          uint32_t totalFileCount, uint32_t completedFileCount, void *userData) {
        auto device = static_cast<DataAcquisitionDevice *>(userData);
        if(device && device->firmwareLogCallback_) {
            device->firmwareLogCallback_(fileName, state, data, dataSize, totalFileCount, completedFileCount);
        }
    }
};

}  // namespace ob
