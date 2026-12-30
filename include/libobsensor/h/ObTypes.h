// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

/**
 * @file ObTypes.h
 * @brief Provide structs commonly used in the SDK, enumerating constant definitions.
 */

#pragma once

#include "Export.h"

#include <stdbool.h>
#include <stdint.h>

#pragma pack(push, 1)  // struct 1-byte align

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ob_context_t                       ob_context;
typedef struct ob_device_t                        ob_device;
typedef struct ob_device_info_t                   ob_device_info;
typedef struct ob_device_list_t                   ob_device_list;
typedef struct ob_record_device_t                 ob_record_device;
typedef struct ob_playback_device_t               ob_playback_device;
typedef struct ob_camera_param_list_t             ob_camera_param_list;
typedef struct ob_sensor_t                        ob_sensor;
typedef struct ob_sensor_list_t                   ob_sensor_list;
typedef struct ob_stream_profile_t                ob_stream_profile;
typedef struct ob_stream_profile_list_t           ob_stream_profile_list;
typedef struct ob_frame_t                         ob_frame;
typedef struct ob_filter_t                        ob_filter;
typedef struct ob_filter_list_t                   ob_filter_list;
typedef struct ob_pipeline_t                      ob_pipeline;
typedef struct ob_config_t                        ob_config;
typedef struct ob_application_config_t            ob_application_config;
typedef struct ob_depth_work_mode_list_t          ob_depth_work_mode_list;
typedef struct ob_device_preset_list_t            ob_device_preset_list;
typedef struct ob_filter_config_schema_list_t     ob_filter_config_schema_list;
typedef struct ob_device_frame_interleave_list_t  ob_device_frame_interleave_list;
typedef struct ob_preset_resolution_config_list_t ob_preset_resolution_config_list;
typedef struct ob_color_preset_list_t             ob_color_preset_list;

#define OB_WIDTH_ANY 0
#define OB_HEIGHT_ANY 0
#define OB_FPS_ANY 0
#define OB_FORMAT_ANY OB_FORMAT_UNKNOWN
#define OB_PROFILE_DEFAULT 0
#define OB_DEFAULT_STRIDE_BYTES 0
#define OB_ACCEL_FULL_SCALE_RANGE_ANY OB_ACCEL_FS_UNKNOWN
#define OB_ACCEL_SAMPLE_RATE_ANY OB_SAMPLE_RATE_UNKNOWN
#define OB_GYRO_FULL_SCALE_RANGE_ANY OB_GYRO_FS_UNKNOWN
#define OB_GYRO_SAMPLE_RATE_ANY OB_SAMPLE_RATE_UNKNOWN
#define OB_MAG_FULL_SCALE_RANGE_ANY OB_MAG_FS_UNKNOWN
#define OB_MAG_SAMPLE_RATE_ANY OB_SAMPLE_RATE_UNKNOWN
#define OB_MAG_ENCODER_SAMPLE_RATE_ANY OB_SAMPLE_RATE_UNKNOWN
#define OB_LIDAR_SCAN_ANY OB_LIDAR_SCAN_UNKNOWN

/**
 * @brief maximum path length
 */
#define OB_PATH_MAX (1024)

/**
 * @brief the permission type of api or property
 */
typedef enum {
    OB_PERMISSION_DENY       = 0,   /**< no permission */
    OB_PERMISSION_READ       = 1,   /**< can read */
    OB_PERMISSION_WRITE      = 2,   /**< can write */
    OB_PERMISSION_READ_WRITE = 3,   /**< can read and write */
    OB_PERMISSION_ANY        = 255, /**< any situation above */
} OBPermissionType,
    ob_permission_type;

/**
 * @brief error code
 */
typedef enum {
    OB_STATUS_OK     = 0, /**< Status OK (success) */
    OB_STATUS_ERROR  = 1, /**< Status error (legacy failure) */
    OB_ERROR_UNKNOWN = 1, /**< Alias for OB_STATUS_ERROR */

    // // 00001 ~ 0999: Common errors (reserved range)
    OB_ERROR_INVALID_PARAMETER       = 100, /**< One or more parameters are invalid */
    OB_ERROR_INVALID_DATA            = 101, /**< Data is invalid or corrupted */
    OB_ERROR_INVALID_DATA_LEN        = 102, /**< Data length is invalid */
    OB_ERROR_BUFFER_TOO_SMALL        = 103, /**< Target buffer is too small to hold data */
    OB_ERROR_MEMORY                  = 104, /**< Memory allocation or access failure */
    OB_ERROR_WAIT_TIMEOUT            = 105, /**< Operation timed out */
    OB_ERROR_NOT_IMPLEMENTED         = 106, /**< Functionality not implemented in SDK */
    OB_ERROR_UNSUPPORTED_OPERATION   = 107, /**< Functionality not implemented in SDK */
    OB_ERROR_WRONG_API_CALL_SEQUENCE = 108, /**< API called in an invalid order or state */
    OB_ERROR_NO_DEVICE               = 109, /**< No available device found */
    OB_ERROR_DEVICE_CONNECT_FAILED   = 110, /**< Failed to connect to device */
    OB_ERROR_DEVICE_ACCESS_DENIED    = 111, /**< Access to device denied */
    OB_ERROR_DEVICE_DISCONNECTED     = 112, /**< Device was disconnected */
    OB_ERROR_DEVICE_UNAVAILABLE      = 113, /**< Device was unavailable */
    OB_ERROR_ITEM_NOT_FOUND          = 114, /**< Specified item or component not found */
    OB_ERROR_IO_FAILURE              = 115, /**< I/O operation failed */
    OB_ERROR_RESOURCE_BUSY           = 116, /**< Resource is busy or locked by another operation */

    // - Pipeline/Frame
    OB_ERROR_FRAME_QUEUE_OVERFLOW = 200, /**< Frame queue overflow */
    OB_ERROR_FRAME_DATA           = 201, /**< Frame data is invalid or corrupted */
    OB_ERROR_FRAME_DATA_LEN       = 202, /**< Frame data length is invalid */

    // 1000 ~ 1999: Device errors
    OB_ERROR_DEVICE_UNKNOWN                  = 1000, /**< Unknown device error */
    OB_ERROR_DEVICE_RESPONSE_BAD_MAGIC       = 1001, /**< Device response has invalid magic number */
    OB_ERROR_DEVICE_RESPONSE_WRONG_ID        = 1002, /**< Device response contains incorrect ID */
    OB_ERROR_DEVICE_RESPONSE_WRONG_OPCODE    = 1003, /**< Device response contains incorrect opcode */
    OB_ERROR_DEVICE_RESPONSE_WRONG_DATA_SIZE = 1004, /**< Device response has incorrect data size */
    OB_ERROR_DEVICE_RESPONSE_ERROR           = 1005, /**< Device response indicates an error */
    OB_ERROR_DEVICE_RESPONSE_WARNING         = 1006, /**< Device response indicates a warning */
    OB_ERROR_DEVICE_RESPONSE_CHANNEL_FAILURE = 1007, /**< Device response channel failure, unable to communicate with the device */
    OB_ERROR_DEVICE_SD_CARD_NOT_DETECTED     = 1008, /**< SD card is not detected by the device */

} OBStatus,
    OBErrorCode, ob_status, ob_error_code;

/**
 * @brief log level, the higher the level, the stronger the log filter
 */
typedef enum {
    OB_LOG_SEVERITY_DEBUG, /**< debug */
    OB_LOG_SEVERITY_INFO,  /**< information */
    OB_LOG_SEVERITY_WARN,  /**< warning */
    OB_LOG_SEVERITY_ERROR, /**< error */
    OB_LOG_SEVERITY_FATAL, /**< fatal error */
    OB_LOG_SEVERITY_OFF    /**< off (close LOG) */
} OBLogSeverity,
    ob_log_severity, DEVICE_LOG_SEVERITY_LEVEL, OBDeviceLogSeverityLevel, ob_device_log_severity_level;
#define OB_LOG_SEVERITY_NONE OB_LOG_SEVERITY_OFF

/**
 * @brief The exception types in the SDK, through the exception type, you can easily determine the specific type of error.
 * For detailed error API interface functions and error logs, please refer to the information of ob_error
 */
typedef enum {
    OB_EXCEPTION_TYPE_UNKNOWN,                 /**< Unknown error, an error not clearly defined by the SDK */
    OB_EXCEPTION_STD_EXCEPTION,                /**< Standard exception, an error caused by the standard library */
    OB_EXCEPTION_TYPE_CAMERA_DISCONNECTED,     /**< Camera/Device has been disconnected, the camera/device is not available */
    OB_EXCEPTION_TYPE_PLATFORM,                /**< An error in the SDK adaptation platform layer, which means an error in the
                                                 implementation of a specific system platform */
    OB_EXCEPTION_TYPE_INVALID_VALUE,           /**< Invalid parameter type exception, need to check input parameter */
    OB_EXCEPTION_TYPE_WRONG_API_CALL_SEQUENCE, /**< Wrong API call sequence, the API is called in the wrong order or the wrong parameter is passed */
    OB_EXCEPTION_TYPE_NOT_IMPLEMENTED,         /**< SDK and firmware have not yet implemented this function or feature */
    OB_EXCEPTION_TYPE_IO,                      /**< SDK access IO exception error */
    OB_EXCEPTION_TYPE_MEMORY,                  /**< SDK access and use memory errors. For example, the frame fails to allocate memory */
    OB_EXCEPTION_TYPE_UNSUPPORTED_OPERATION,   /**< Unsupported operation type error by SDK or device */
    OB_EXCEPTION_TYPE_ACCESS_DENIED,           /**< Device access denied */
    OB_EXCEPTION_TYPE_DEVICE_UNAVAILABLE,      /**< Camera or Device is not available */
    OB_EXCEPTION_TYPE_INVALID_DATA,            /**< Runtime data is invalid, check data content or size */
    OB_EXCEPTION_TYPE_NOT_FOUND,               /**< The requested item was not found */
    OB_EXCEPTION_TYPE_RESOURCE_BUSY,           /**< Resource is busy or locked by another operation */
    OB_EXCEPTION_TYPE_LICENSE_VERIFY_FAILED,   /**< License verification failed, the device/feature license is missing, invalid or expired */
} OBExceptionType,
    ob_exception_type;

/**
 * @brief The error class exposed by the SDK, users can get detailed error information according to the error
 */
typedef struct ob_error {
    ob_status         status;          ///< Describe the status code of the error, as compatible with previous customer status code requirements
    char              message[256];    ///< Describe the detailed error log
    char              function[256];   ///< Describe the name of the function where the error occurred
    char              args[256];       ///< Describes the parameters passed to the function when an error occurs. Used to check whether the parameter is wrong
    ob_exception_type exception_type;  ///< The description is the specific error type of the SDK
} ob_error;

/**
 * @brief GVCP port scheme
 */
typedef enum {
    OB_GVCP_PORT_SCHEME_STANDARD = 0, /**< Standard GVCP port (3956) */
    OB_GVCP_PORT_SCHEME_B        = 1, /**< Vendor-defined GVCP port scheme */
} OBGvcpPortScheme,
    ob_gvcp_port_scheme;

/**
 * @brief Enumeration value describing the sensor type
 */
typedef enum {
    OB_SENSOR_UNKNOWN          = 0,  /**< Unknown type sensor */
    OB_SENSOR_IR               = 1,  /**< IR */
    OB_SENSOR_COLOR            = 2,  /**< Color */
    OB_SENSOR_DEPTH            = 3,  /**< Depth */
    OB_SENSOR_ACCEL            = 4,  /**< Accel */
    OB_SENSOR_GYRO             = 5,  /**< Gyro */
    OB_SENSOR_IR_LEFT          = 6,  /**< left IR for stereo camera*/
    OB_SENSOR_IR_RIGHT         = 7,  /**< Right IR for stereo camera*/
    OB_SENSOR_RAW_PHASE        = 8,  /**< Raw Phase */
    OB_SENSOR_CONFIDENCE       = 9,  /**< Confidence */
    OB_SENSOR_LIDAR            = 10, /**< LiDAR */
    OB_SENSOR_COLOR_LEFT       = 11, /**< Left Color */
    OB_SENSOR_COLOR_RIGHT      = 12, /**< Right Color */
    OB_SENSOR_AUDIO            = 13, /**< Audio (microphone) */
    OB_SENSOR_COLOR_SIDE_LEFT  = 14, /**< Side left Color */
    OB_SENSOR_COLOR_SIDE_RIGHT = 15, /**< Side right Color */
    OB_SENSOR_COLOR_TOP        = 16, /**< Top Color */
    OB_SENSOR_MAG              = 17, /**< Magnetometer */
    OB_SENSOR_MAG_ENCODER      = 18, /**< Magnetic angle encoder (e.g. MT6826S) */
    OB_SENSOR_COLOR_LEFT_EYE    = 19, /**< Left eye Color */
    OB_SENSOR_COLOR_RIGHT_EYE   = 20, /**< Right eye Color */
    OB_SENSOR_COLOR_LEFT_FRONT  = 21, /**< Left front Color */
    OB_SENSOR_COLOR_RIGHT_FRONT = 22, /**< Right front Color */
    OB_SENSOR_ACCEL_LEFT  = 23,      /**< Left accelerometer */
    OB_SENSOR_ACCEL_RIGHT = 24,      /**< Right accelerometer */
    OB_SENSOR_GYRO_LEFT   = 25,      /**< Left gyroscope */
    OB_SENSOR_GYRO_RIGHT  = 26,      /**< Right gyroscope */
    OB_SENSOR_RAW_DATA    = 27,      /**< Raw data stream */
    OB_SENSOR_TYPE_COUNT  = 28,      /**The total number of sensor types, is not a valid sensor type */
} OBSensorType,
    ob_sensor_type;

/**
 * @brief Enumeration value describing the type of data stream
 */
typedef enum {
    OB_STREAM_UNKNOWN          = -1, /**< Unknown type stream */
    OB_STREAM_VIDEO            = 0,  /**< Video stream (infrared, color, depth streams are all video streams) */
    OB_STREAM_IR               = 1,  /**< IR stream */
    OB_STREAM_COLOR            = 2,  /**< color stream */
    OB_STREAM_DEPTH            = 3,  /**< depth stream */
    OB_STREAM_ACCEL            = 4,  /**< Accelerometer data stream */
    OB_STREAM_GYRO             = 5,  /**< Gyroscope data stream */
    OB_STREAM_IR_LEFT          = 6,  /**< Left IR stream for stereo camera */
    OB_STREAM_IR_RIGHT         = 7,  /**< Right IR stream for stereo camera */
    OB_STREAM_RAW_PHASE        = 8,  /**< RawPhase Stream */
    OB_STREAM_CONFIDENCE       = 9,  /**< Confidence Stream*/
    OB_STREAM_LIDAR            = 10, /**< LiDAR Stream for LiDAR device*/
    OB_STREAM_COLOR_LEFT       = 11, /**< Left Color stream */
    OB_STREAM_COLOR_RIGHT      = 12, /**< Right Color stream */
    OB_STREAM_AUDIO            = 13, /**< Audio (microphone) stream */
    OB_STREAM_COLOR_SIDE_LEFT  = 14, /**< Side left Color stream */
    OB_STREAM_COLOR_SIDE_RIGHT = 15, /**< Side right Color stream */
    OB_STREAM_COLOR_TOP        = 16, /**< Top Color stream */
    OB_STREAM_MAG              = 17, /**< Magnetometer data stream */
    OB_STREAM_MAG_ENCODER      = 18, /**< Magnetic angle encoder data stream (e.g. MT6826S) */
    OB_STREAM_COLOR_LEFT_EYE    = 19, /**< Left eye Color stream */
    OB_STREAM_COLOR_RIGHT_EYE   = 20, /**< Right eye Color stream */
    OB_STREAM_COLOR_LEFT_FRONT  = 21, /**< Left front Color stream */
    OB_STREAM_COLOR_RIGHT_FRONT = 22, /**< Right front Color stream */
    OB_STREAM_ACCEL_LEFT  = 23,      /**< Left accelerometer stream */
    OB_STREAM_ACCEL_RIGHT = 24,      /**< Right accelerometer stream */
    OB_STREAM_GYRO_LEFT   = 25,      /**< Left gyroscope stream */
    OB_STREAM_GYRO_RIGHT  = 26,      /**< Right gyroscope stream */
    OB_STREAM_RAW_DATA    = 27,      /**< Raw data stream */
    OB_STREAM_TYPE_COUNT  = 28,      /**< The total number of stream type,is not a valid stream type */
} OBStreamType,
    ob_stream_type;

/**
 * @brief Enumeration value describing the type of frame
 */
typedef enum {
    OB_FRAME_UNKNOWN          = -1, /**< Unknown frame type */
    OB_FRAME_VIDEO            = 0,  /**< Video frame */
    OB_FRAME_IR               = 1,  /**< IR frame */
    OB_FRAME_COLOR            = 2,  /**< Color frame */
    OB_FRAME_DEPTH            = 3,  /**< Depth frame */
    OB_FRAME_ACCEL            = 4,  /**< Accelerometer data frame */
    OB_FRAME_SET              = 5,  /**< Frame collection (internally contains a variety of data frames) */
    OB_FRAME_POINTS           = 6,  /**< Point cloud frame */
    OB_FRAME_GYRO             = 7,  /**< Gyroscope data frame */
    OB_FRAME_IR_LEFT          = 8,  /**< Left IR frame for stereo camera */
    OB_FRAME_IR_RIGHT         = 9,  /**< Right IR frame for stereo camera */
    OB_FRAME_RAW_PHASE        = 10, /**< Raw Phase frame*/
    OB_FRAME_CONFIDENCE       = 11, /**< Confidence frame*/
    OB_FRAME_LIDAR_POINTS     = 12, /**< LiDAR point3d cloud frame*/
    OB_FRAME_COLOR_LEFT       = 13, /**< Left Color frame */
    OB_FRAME_COLOR_RIGHT      = 14, /**< Right Color frame */
    OB_FRAME_AUDIO            = 15, /**< Audio (microphone) frame */
    OB_FRAME_COLOR_SIDE_LEFT  = 16, /**< Side left Color frame */
    OB_FRAME_COLOR_SIDE_RIGHT = 17, /**< Side right Color frame */
    OB_FRAME_COLOR_TOP        = 18, /**< Top Color frame */
    OB_FRAME_MAG              = 19, /**< Magnetometer data frame */
    OB_FRAME_MAG_ENCODER      = 20, /**< Magnetic angle encoder data frame (e.g. MT6826S) */
    OB_FRAME_COLOR_LEFT_EYE    = 21, /**< Left eye Color frame */
    OB_FRAME_COLOR_RIGHT_EYE   = 22, /**< Right eye Color frame */
    OB_FRAME_COLOR_LEFT_FRONT  = 23, /**< Left front Color frame */
    OB_FRAME_COLOR_RIGHT_FRONT = 24, /**< Right front Color frame */
    OB_FRAME_ACCEL_LEFT  = 25,      /**< Left accelerometer frame */
    OB_FRAME_ACCEL_RIGHT = 26,      /**< Right accelerometer frame */
    OB_FRAME_GYRO_LEFT   = 27,      /**< Left gyroscope frame */
    OB_FRAME_GYRO_RIGHT  = 28,      /**< Right gyroscope frame */
    OB_FRAME_RAW_DATA    = 29,      /**< Raw data frame */
    OB_FRAME_TYPE_COUNT  = 30,      /**< The total number of frame types, is not a valid frame type */
} OBFrameType,
    ob_frame_type;

/**
 * @brief Enumeration value describing the pixel type of frame (usually used for depth frame)
 *
 */
typedef enum {
    OB_PIXEL_UNKNOWN   = -1,  // Unknown pixel type, or undefined pixel type for current frame
    OB_PIXEL_DEPTH     = 0,   // Depth pixel type, the value of the pixel is the distance from the camera to the object
    OB_PIXEL_DISPARITY = 2,   // Disparity for structured light camera
    OB_PIXEL_RAW_PHASE = 3,   // Raw phase for tof camera
    OB_PIXEL_TOF_DEPTH = 4,   // Depth for tof camera
} OBPixelType,
    ob_pixel_type;

/**
 * @brief Enumeration value describing the pixel format
 */
typedef enum {
    OB_FORMAT_UNKNOWN            = -1, /**< unknown format */
    OB_FORMAT_YUYV               = 0,  /**< YUYV format */
    OB_FORMAT_YUY2               = 1,  /**< YUY2 format (the actual format is the same as YUYV) */
    OB_FORMAT_UYVY               = 2,  /**< UYVY format */
    OB_FORMAT_NV12               = 3,  /**< NV12 format */
    OB_FORMAT_NV21               = 4,  /**< NV21 format */
    OB_FORMAT_MJPG               = 5,  /**< MJPEG encoding format */
    OB_FORMAT_H264               = 6,  /**< H.264 encoding format */
    OB_FORMAT_H265               = 7,  /**< H.265 encoding format */
    OB_FORMAT_Y16                = 8,  /**< Y16 format, 16-bit per pixel, single-channel*/
    OB_FORMAT_Y8                 = 9,  /**< Y8 format, 8-bit per pixel, single-channel */
    OB_FORMAT_Y10                = 10, /**< Y10 format, 10-bit per pixel, single-channel(SDK will unpack into Y16 by default) */
    OB_FORMAT_Y11                = 11, /**< Y11 format, 11-bit per pixel, single-channel (SDK will unpack into Y16 by default) */
    OB_FORMAT_Y12                = 12, /**< Y12 format, 12-bit per pixel, single-channel(SDK will unpack into Y16 by default) */
    OB_FORMAT_GRAY               = 13, /**< GRAY (the actual format is the same as YUYV) */
    OB_FORMAT_HEVC               = 14, /**< HEVC encoding format (the actual format is the same as H265) */
    OB_FORMAT_I420               = 15, /**< I420 format */
    OB_FORMAT_ACCEL              = 16, /**< Acceleration data format */
    OB_FORMAT_GYRO               = 17, /**< Gyroscope data format */
    OB_FORMAT_MAG                = 18, /**< Magnetometer data format */
    OB_FORMAT_POINT              = 19, /**< XYZ 3D coordinate point format, @ref OBPoint */
    OB_FORMAT_RGB_POINT          = 20, /**< XYZ 3D coordinate point format with RGB information, @ref OBColorPoint */
    OB_FORMAT_RLE                = 21, /**< RLE pressure test format (SDK will be unpacked into Y16 by default) */
    OB_FORMAT_RGB                = 22, /**< RGB format (actual RGB888)  */
    OB_FORMAT_BGR                = 23, /**< BGR format (actual BGR888) */
    OB_FORMAT_Y14                = 24, /**< Y14 format, 14-bit per pixel, single-channel (SDK will unpack into Y16 by default) */
    OB_FORMAT_BGRA               = 25, /**< BGRA format */
    OB_FORMAT_COMPRESSED         = 26, /**< Compression format */
    OB_FORMAT_RVL                = 27, /**< RVL pressure test format (SDK will be unpacked into Y16 by default) */
    OB_FORMAT_Z16                = 28, /**< Is same as Y16*/
    OB_FORMAT_YV12               = 29, /**< Is same as Y12, using for right ir stream*/
    OB_FORMAT_BA81               = 30, /**< Is same as Y8, using for right ir stream*/
    OB_FORMAT_RGBA               = 31, /**< RGBA format */
    OB_FORMAT_BYR2               = 32, /**< byr2 format */
    OB_FORMAT_RW16               = 33, /**< RAW16 format */
    OB_FORMAT_Y12C4              = 34, /**<  Y12C4 format */
    OB_FORMAT_LIDAR_POINT        = 35, /**< XYZ 3D coordinate point format with LiDAR information, @ref OBLiDARPoint */
    OB_FORMAT_LIDAR_SPHERE_POINT = 36, /**< Spherical coordinate point format with LiDAR information, @ref OBLiDARSpherePoint */
    OB_FORMAT_LIDAR_SCAN         = 37, /**< LiDAR single-line scan mode data format, @ref OBLiDARScanPoint */
    OB_FORMAT_LIDAR_CALIBRATION  = 38, /**< LiDAR calibration mode point format */
    OB_FORMAT_PCM                = 39, /**< PCM audio format (first version fixed at 16-bit little-endian) */
    OB_FORMAT_MAG_ENCODER        = 40, /**< Magnetic angle encoder data format, @ref OBMagEncoderFrameData */
    OB_FORMAT_RAW_DATA           = 41, /**< Raw data format */
} OBFormat,
    ob_format;

/**
 * @brief Firmware recording stream profile.
 *
 * This is an application-facing structure. The SDK converts it to the fixed
 * firmware wire layout before sending property 1096.
 * For video profiles, formatType uses @ref ob_format.
 */
typedef struct {
    uint16_t sensorType; /**< enum value of @ref ob_sensor_type */
    union {
        struct {
            uint32_t width;
            uint32_t height;
            uint32_t fps;
            uint32_t formatType; /**< enum value of @ref ob_format */
        } video;
        struct {
            uint16_t fullScaleRange; /**< enum value of @ref ob_accel_full_scale_range */
            uint16_t sampleRate;     /**< enum value of @ref ob_accel_sample_rate */
        } accel;
        struct {
            uint16_t fullScaleRange; /**< enum value of @ref ob_gyro_full_scale_range */
            uint16_t sampleRate;     /**< enum value of @ref ob_gyro_sample_rate */
        } gyro;
        struct {
            uint16_t fullScaleRange; /**< enum value of @ref ob_mag_full_scale_range */
            uint16_t sampleRate;     /**< enum value of @ref ob_mag_sample_rate */
        } mag;
        struct {
            uint16_t sampleRate; /**< enum value of @ref ob_mag_encoder_sample_rate */
        } magEncoder;
    } profile;
} OBFwRecordStreamProfile, ob_fw_record_stream_profile;

/**
 * @brief Container format used by firmware SD-card recording.
 *
 * The value is configured through @ref OB_PROP_FW_RECORDING_FORMAT_INT.
 */
typedef enum {
    OB_FW_RECORDING_FORMAT_MCAP = 0, /**< MCAP container format. */
    OB_FW_RECORDING_FORMAT_MP4  = 1, /**< MP4 container format. */
} OBFwRecordingFormat,
    ob_fw_recording_format;

/** Maximum UTF-8 MCAP topic size, including the terminating NUL character. */
#define OB_FW_RECORDING_MCAP_TOPIC_MAX_LENGTH 128

/**
 * @brief Firmware recording MCAP topic source type.
 *
 * This type is independent of @ref ob_stream_type and is used only by the
 * firmware recording MCAP topic-list protocol.
 */
typedef enum {
    OB_FW_MCAP_TOPIC_COLOR            = 0, /**< Single Color stream. */
    OB_FW_MCAP_TOPIC_COLOR_LEFT       = 1, /**< Left front Color stream. */
    OB_FW_MCAP_TOPIC_COLOR_RIGHT      = 2, /**< Right front Color stream. */
    OB_FW_MCAP_TOPIC_COLOR_SIDE_LEFT  = 3, /**< Left side Color stream. */
    OB_FW_MCAP_TOPIC_COLOR_SIDE_RIGHT = 4, /**< Right side Color stream. */
    OB_FW_MCAP_TOPIC_ACCEL            = 5, /**< Accelerometer stream. */
    OB_FW_MCAP_TOPIC_GYRO             = 6, /**< Gyroscope stream. */
    OB_FW_MCAP_TOPIC_AUDIO            = 7, /**< Audio stream. */
} OBFwRecordingMcapTopicType,
    ob_fw_recording_mcap_topic_type;

/**
 * @brief Custom MCAP topic assigned to one firmware-recorded stream.
 *
 * A topic list is a contiguous array of this fixed-size structure. The
 * structure is 130 bytes, so every topic-list payload has an even length.
 * @ref topicType stores an @ref ob_fw_recording_mcap_topic_type enum value in
 * the firmware's fixed 16-bit wire representation.
 */
typedef struct {
    uint16_t topicType;                                    /**< enum value of @ref ob_fw_recording_mcap_topic_type */
    char     topic[OB_FW_RECORDING_MCAP_TOPIC_MAX_LENGTH]; /**< UTF-8, NUL-terminated MCAP topic */
} OBFwRecordingMcapTopic, ob_fw_recording_mcap_topic;

#define OB_FW_RECORDING_PART_NAME_SIZE 16U
#define OB_FW_RECORDING_PART_LIST_VERSION 1U

#pragma pack(push, 1)
typedef struct {
    uint16_t protocol_version; /**< Must be @ref OB_FW_RECORDING_PART_LIST_VERSION. */
    uint16_t entry_size;       /**< Must be @ref OB_FW_RECORDING_PART_NAME_SIZE. */
    uint32_t part_count;       /**< Number of recording part entries. */
} OBFwRecordingPartListHeader, ob_fw_recording_part_list_header;

typedef struct {
    char name[OB_FW_RECORDING_PART_NAME_SIZE]; /**< Final recording part directory name. */
} OBFwRecordingPartEntry, ob_fw_recording_part_entry;
#pragma pack(pop)

#define OB_FORMAT_RGB888 OB_FORMAT_RGB  // Alias of OB_FORMAT_RGB for compatibility
#define OB_FORMAT_MJPEG OB_FORMAT_MJPG  // Alias of OB_FORMAT_MJPG for compatibility

// Check if the format is a fixed data size format
#define IS_FIXED_SIZE_FORMAT(format)                                                                                                         \
    (format != OB_FORMAT_MJPG && format != OB_FORMAT_H264 && format != OB_FORMAT_H265 && format != OB_FORMAT_HEVC && format != OB_FORMAT_RLE \
     && format != OB_FORMAT_RVL)

// Check if the format is a packed format, which means the data of pixels is not continuous or bytes aligned in memory
#define IS_PACKED_FORMAT(format) \
    (format == OB_FORMAT_Y10 || format == OB_FORMAT_Y11 || format == OB_FORMAT_Y12 || format == OB_FORMAT_Y14 || format == OB_FORMAT_RLE)

/**
 * @brief Enumeration value describing the firmware upgrade status
 */
typedef enum {
    STAT_DONE_REBOOT_AND_REUPDATE = 7,   /**< update completed and device requires manual reboot and a second update*/
    STAT_DONE_WITH_DUPLICATES     = 6,   /**< update completed, but some files were duplicated and ignored */
    STAT_VERIFY_SUCCESS           = 5,   /**< Image file verifify success */
    STAT_FILE_TRANSFER            = 4,   /**< file transfer */
    STAT_DONE                     = 3,   /**< update completed */
    STAT_IN_PROGRESS              = 2,   /**< upgrade in process */
    STAT_START                    = 1,   /**< start the upgrade */
    STAT_VERIFY_IMAGE             = 0,   /**< Image file verification */
    ERR_VERIFY                    = -1,  /**< Verification failed */
    ERR_PROGRAM                   = -2,  /**< Program execution failed */
    ERR_ERASE                     = -3,  /**< Flash parameter failed */
    ERR_FLASH_TYPE                = -4,  /**< Flash type error */
    ERR_IMAGE_SIZE                = -5,  /**< Image file size error */
    ERR_OTHER                     = -6,  /**< other errors */
    ERR_DDR                       = -7,  /**< DDR access error */
    ERR_TIMEOUT                   = -8,  /**< timeout error */
    ERR_MISMATCH                  = -9,  /**< Mismatch firmware error */
    ERR_UNSUPPORT_DEV             = -10, /**< Unsupported device error */
    ERR_INVALID_COUNT             = -11, /**< invalid firmware/preset count */
    ERR_FILE_READ                 = -12, /**< Read image file error */
    ERR_TRANSFER                  = -13  /**< Transfer failed */
} OBUpgradeState,
    OBFwUpdateState, ob_upgrade_state, ob_fw_update_state;

/**
 * @brief Enumeration value describing the file transfer status
 */
typedef enum {
    FILE_TRAN_STAT_TRANSFER         = 2,  /**< File transfer */
    FILE_TRAN_STAT_DONE             = 1,  /**< File transfer succeeded */
    FILE_TRAN_STAT_PREPAR           = 0,  /**< Preparing */
    FILE_TRAN_ERR_DDR               = -1, /**< DDR access failed */
    FILE_TRAN_ERR_NOT_ENOUGH_SPACE  = -2, /**< Insufficient target space error */
    FILE_TRAN_ERR_PATH_NOT_WRITABLE = -3, /**< Destination path is not writable */
    FILE_TRAN_ERR_MD5_ERROR         = -4, /**< MD5 checksum error */
    FILE_TRAN_ERR_WRITE_FLASH_ERROR = -5, /**< Write flash error */
    FILE_TRAN_ERR_TIMEOUT           = -6  /**< Timeout error */
} OBFileTranState,
    ob_file_tran_state;

/**
 * @brief Enumeration value describing the data transfer status
 */
typedef enum {
    DATA_TRAN_STAT_VERIFY_DONE  = 4,  /**< data verify done */
    DATA_TRAN_STAT_STOPPED      = 3,  /**< data transfer stoped */
    DATA_TRAN_STAT_DONE         = 2,  /**< data transfer completed */
    DATA_TRAN_STAT_VERIFYING    = 1,  /**< data verifying */
    DATA_TRAN_STAT_TRANSFERRING = 0,  /**< data transferring */
    DATA_TRAN_ERR_BUSY          = -1, /**< Transmission is busy */
    DATA_TRAN_ERR_UNSUPPORTED   = -2, /**< Not supported */
    DATA_TRAN_ERR_TRAN_FAILED   = -3, /**< Transfer failed */
    DATA_TRAN_ERR_VERIFY_FAILED = -4, /**< Test failed */
    DATA_TRAN_ERR_OTHER         = -5  /**< Other errors */
} OBDataTranState,
    ob_data_tran_state;

/**
 * @brief Structure for transmitting data blocks
 */
typedef struct {
    uint8_t *data;          ///< Pointer to current block data
    uint32_t size;          ///< Length of current block data
    uint32_t offset;        ///< Offset of current data block relative to complete data
    uint32_t fullDataSize;  ///< Size of full data
} OBDataChunk, ob_data_chunk;

/**
 * @brief A read-only, non-owning view over a byte buffer (a data pointer plus its size)
 */
typedef struct {
    const uint8_t *data;      ///< Pointer to the data
    uint32_t       dataSize;  ///< Size of the data in bytes
} OBDataView, ob_data_view;

/**
 * @brief Ego firmware log export packet status.
 */
typedef enum {
    OB_FW_LOG_PACKET_BEGIN = 0, /**< First packet of a log file */
    OB_FW_LOG_PACKET_DATA  = 1, /**< Middle packet of a log file */
    OB_FW_LOG_PACKET_END   = 2, /**< Last packet of a log file */
} OBFwLogPacketState,
    ob_fw_log_packet_state;

/**
 * @brief Structure for integer range
 */
typedef struct {
    int32_t cur;   ///< Current value
    int32_t max;   ///< Maximum value
    int32_t min;   ///< Minimum value
    int32_t step;  ///< Step value
    int32_t def;   ///< Default value
} OBIntPropertyRange, ob_int_property_range;

/**
 * @brief Structure for float range
 */
typedef struct {
    float cur;   ///< Current value
    float max;   ///< Maximum value
    float min;   ///< Minimum value
    float step;  ///< Step value
    float def;   ///< Default value
} OBFloatPropertyRange, ob_float_property_range;

/**
 * @brief Structure for float range
 */
typedef struct {
    uint16_t cur;   ///< Current value
    uint16_t max;   ///< Maximum value
    uint16_t min;   ///< Minimum value
    uint16_t step;  ///< Step value
    uint16_t def;   ///< Default value
} OBUint16PropertyRange, ob_uint16_property_range;

/**
 * @brief Structure for float range
 */
typedef struct {
    uint8_t cur;   ///< Current value
    uint8_t max;   ///< Maximum value
    uint8_t min;   ///< Minimum value
    uint8_t step;  ///< Step value
    uint8_t def;   ///< Default value
} OBUint8PropertyRange, ob_uint8_property_range;

/**
 * @brief Structure for boolean range
 */
typedef struct {
    bool cur;   ///< Current value
    bool max;   ///< Maximum value
    bool min;   ///< Minimum value
    bool step;  ///< Step value
    bool def;   ///< Default value
} OBBoolPropertyRange, ob_bool_property_range;

/** \brief Distortion model: defines how pixel coordinates should be mapped to sensor coordinates. */
typedef enum {
    OB_DISTORTION_NONE,                   /**< Rectilinear images. No distortion compensation required. */
    OB_DISTORTION_MODIFIED_BROWN_CONRADY, /**< Equivalent to Brown-Conrady distortion, except that tangential distortion is applied to radially distorted points
                                           */
    OB_DISTORTION_INVERSE_BROWN_CONRADY,  /**< Equivalent to Brown-Conrady distortion, except undistorts image instead of distorting it */
    OB_DISTORTION_BROWN_CONRADY,          /**< Unmodified Brown-Conrady distortion model */
    OB_DISTORTION_BROWN_CONRADY_K6,       /**< Unmodified Brown-Conrady distortion model with k6 supported */
    OB_DISTORTION_KANNALA_BRANDT4,        /**< Kannala-Brandt distortion model */
} OBCameraDistortionModel,
    ob_camera_distortion_model;

/**
 * @brief Structure for camera intrinsic parameters
 */
typedef struct {
    float   fx;      ///< Focal length in x direction
    float   fy;      ///< Focal length in y direction
    float   cx;      ///< Optical center abscissa
    float   cy;      ///< Optical center ordinate
    int16_t width;   ///< Image width
    int16_t height;  ///< Image height
} OBCameraIntrinsic, ob_camera_intrinsic;

/**
 * @brief Structure for accelerometer intrinsic parameters
 */
typedef struct {
    double noiseDensity;          ///< In-run bias instability
    double randomWalk;            ///< random walk
    double referenceTemp;         ///< reference temperature
    double bias[3];               ///< bias for x, y, z axis
    double gravity[3];            ///< gravity direction for x, y, z axis
    double scaleMisalignment[9];  ///< scale factor and three-axis non-orthogonal error
    double tempSlope[9];          ///< linear temperature drift coefficient
} OBAccelIntrinsic, ob_accel_intrinsic;

/**
 * @brief Structure for gyroscope intrinsic parameters
 */
typedef struct {
    double noiseDensity;          ///< In-run bias instability
    double randomWalk;            ///< random walk
    double referenceTemp;         ///< reference temperature
    double bias[3];               ///< bias for x, y, z axis
    double scaleMisalignment[9];  ///< scale factor and three-axis non-orthogonal error
    double tempSlope[9];          ///< linear temperature drift coefficient
} OBGyroIntrinsic, ob_gyro_intrinsic;

/**
 * @brief Structure for distortion parameters
 */
typedef struct {
    float                   k1;  ///< Radial distortion factor 1
    float                   k2;  ///< Radial distortion factor 2
    float                   k3;  ///< Radial distortion factor 3
    float                   k4;  ///< Radial distortion factor 4
    float                   k5;  ///< Radial distortion factor 5
    float                   k6;  ///< Radial distortion factor 6
    float                   p1;  ///< Tangential distortion factor 1
    float                   p2;  ///< Tangential distortion factor 2
    OBCameraDistortionModel model;
} OBCameraDistortion, ob_camera_distortion;

/**
 * @brief Structure for rotation/transformation
 */
typedef struct {
    float rot[9];    ///< Rotation matrix
    float trans[3];  ///< Transformation matrix in millimeters
} OBD2CTransform, ob_d2c_transform, OBTransform, ob_transform, OBExtrinsic, ob_extrinsic;

/**
 * @brief Structure for camera parameters
 */
typedef struct {
    OBCameraIntrinsic  depthIntrinsic;   ///< Depth camera internal parameters
    OBCameraIntrinsic  rgbIntrinsic;     ///< Color camera internal parameters
    OBCameraDistortion depthDistortion;  ///< Depth camera distortion parameters
    OBCameraDistortion rgbDistortion;    ///< Color camera distortion parameters
    OBD2CTransform     transform;        ///< Rotation/transformation matrix
    bool               isMirrored;       ///< Whether the image frame corresponding to this group of parameters is mirrored
} OBCameraParam, ob_camera_param;

typedef struct {
    int16_t width;                  ///< width
    int16_t height;                 ///< height
    int     irDecimationFactor;     ///< ir decimation factor
    int     depthDecimationFactor;  ///< depth decimation factor
} OBPresetResolutionConfig, ob_preset_resolution_ratio_config;

/** Number of slots in the fixed-layout camera calibration structure. */
enum { OB_CALIBRATION_PARAM_SENSOR_COUNT = 23 };

/**
 * @brief calibration parameters
 */
typedef struct {
    OBCameraIntrinsic  intrinsics[OB_CALIBRATION_PARAM_SENSOR_COUNT];  ///< Sensor internal parameters
    OBCameraDistortion distortion[OB_CALIBRATION_PARAM_SENSOR_COUNT];  ///< Sensor distortion
    OBExtrinsic        extrinsics[OB_CALIBRATION_PARAM_SENSOR_COUNT][OB_CALIBRATION_PARAM_SENSOR_COUNT];  ///< 3D transform from source to target.
} OBCalibrationParam, ob_calibration_param;

/**
 * @brief Configuration for depth margin filter
 */
typedef struct {
    int      margin_x_th;       ///< Horizontal threshold settings
    int      margin_y_th;       ///< Vertical threshold settings
    int      limit_x_th;        ///< Maximum horizontal threshold
    int      limit_y_th;        ///< Maximum vertical threshold
    uint32_t width;             ///< Image width
    uint32_t height;            ///< Image height
    bool     enable_direction;  ///< Set to true for horizontal and vertical, false for horizontal only
} ob_margin_filter_config, OBMarginFilterConfig;

/**
 * @brief Configuration for mgc filter
 */
typedef struct {
    uint32_t width;
    uint32_t height;
    int      max_width_left;
    int      max_width_right;
    int      max_radius;
    int      margin_x_th;
    int      margin_y_th;
    int      limit_x_th;
    int      limit_y_th;
} OBMGCFilterConfig, ob_mgc_filter_config;

/**
 * @brief Alignment mode
 */
typedef enum {
    ALIGN_DISABLE,     /**< Turn off alignment */
    ALIGN_D2C_HW_MODE, /**< Hardware D2C alignment mode */
    ALIGN_D2C_SW_MODE, /**< Software D2C alignment mode */
    ALIGN_C2D_SW_MODE, /**< Software C2D alignment mode */
} OBAlignMode,
    ob_align_mode;

/**
 * @brief Camera performance mode
 */
typedef enum {
    ADAPTIVE_PERFORMANCE_MODE, /**< Camera adaptive mode */
    HIGH_PERFORMANCE_MODE,     /**< High Performance Mode */
} OBCameraPerformanceMode,
    ob_camera_performance_mode;

/**
 * @brief Rectangle
 */
typedef struct {
    uint32_t x;       ///< Origin coordinate x
    uint32_t y;       ///< Origin coordinate y
    uint32_t width;   ///< Rectangle width
    uint32_t height;  ///< Rectangle height
} OBRect, ob_rect;

/**
 * @brief Enumeration of format conversion types
 */
typedef enum {
    FORMAT_YUYV_TO_RGB = 0, /**< YUYV to RGB */
    FORMAT_I420_TO_RGB,     /**< I420 to RGB */
    FORMAT_NV21_TO_RGB,     /**< NV21 to RGB */
    FORMAT_NV12_TO_RGB,     /**< NV12 to RGB */
    FORMAT_MJPG_TO_I420,    /**< MJPG to I420 */
    FORMAT_RGB_TO_BGR,      /**< RGB888 to BGR */
    FORMAT_MJPG_TO_NV21,    /**< MJPG to NV21 */
    FORMAT_MJPG_TO_RGB,     /**< MJPG to RGB */
    FORMAT_MJPG_TO_BGR,     /**< MJPG to BGR */
    FORMAT_MJPG_TO_BGRA,    /**< MJPG to BGRA */
    FORMAT_UYVY_TO_RGB,     /**< UYVY to RGB */
    FORMAT_BGR_TO_RGB,      /**< BGR to RGB */
    FORMAT_MJPG_TO_NV12,    /**< MJPG to NV12 */
    FORMAT_YUYV_TO_BGR,     /**< YUYV to BGR */
    FORMAT_YUYV_TO_RGBA,    /**< YUYV to RGBA */
    FORMAT_YUYV_TO_BGRA,    /**< YUYV to BGRA */
    FORMAT_YUYV_TO_Y16,     /**< YUYV to Y16 */
    FORMAT_YUYV_TO_Y8,      /**< YUYV to Y8 */
    FORMAT_RGBA_TO_RGB,     /**< RGBA to RGB */
    FORMAT_BGRA_TO_BGR,     /**< BGRA to BGR */
    FORMAT_Y16_TO_RGB,      /**< Y16 to RGB */
    FORMAT_Y8_TO_RGB,       /**< Y8 to RGB */
} OBConvertFormat,
    ob_convert_format;

// DEPRECATED: Only used for old version program compatibility, will be completely deleted in subsequent iterative versions
#define FORMAT_MJPEG_TO_I420 FORMAT_MJPG_TO_I420
#define FORMAT_MJPEG_TO_NV21 FORMAT_MJPG_TO_NV21
#define FORMAT_MJPEG_TO_BGRA FORMAT_MJPG_TO_BGRA
#define FORMAT_YUYV_TO_RGB888 FORMAT_YUYV_TO_RGB
#define FORMAT_I420_TO_RGB888 FORMAT_I420_TO_RGB
#define FORMAT_NV21_TO_RGB888 FORMAT_NV21_TO_RGB
#define FORMAT_NV12_TO_RGB888 FORMAT_NV12_TO_RGB
#define FORMAT_UYVY_TO_RGB888 FORMAT_UYVY_TO_RGB
#define FORMAT_MJPG_TO_RGB888 FORMAT_MJPG_TO_RGB
#define FORMAT_MJPG_TO_BGR888 FORMAT_MJPG_TO_BGR
#define FORMAT_MJPEG_TO_RGB888 FORMAT_MJPG_TO_RGB
#define FORMAT_MJPEG_TO_BGR888 FORMAT_MJPG_TO_BGR
#define FORMAT_RGB888_TO_BGR FORMAT_RGB_TO_BGR

/**
 * @brief Enumeration of IMU sample rate values (gyroscope or accelerometer)
 */
typedef enum {
    OB_SAMPLE_RATE_UNKNOWN   = 0,
    OB_SAMPLE_RATE_1_5625_HZ = 1,  /**< 1.5625Hz */
    OB_SAMPLE_RATE_3_125_HZ  = 2,  /**< 3.125Hz */
    OB_SAMPLE_RATE_6_25_HZ   = 3,  /**< 6.25Hz */
    OB_SAMPLE_RATE_12_5_HZ   = 4,  /**< 12.5Hz */
    OB_SAMPLE_RATE_25_HZ     = 5,  /**< 25Hz */
    OB_SAMPLE_RATE_50_HZ     = 6,  /**< 50Hz */
    OB_SAMPLE_RATE_100_HZ    = 7,  /**< 100Hz */
    OB_SAMPLE_RATE_200_HZ    = 8,  /**< 200Hz */
    OB_SAMPLE_RATE_500_HZ    = 9,  /**< 500Hz */
    OB_SAMPLE_RATE_1_KHZ     = 10, /**< 1KHz */
    OB_SAMPLE_RATE_2_KHZ     = 11, /**< 2KHz */
    OB_SAMPLE_RATE_4_KHZ     = 12, /**< 4KHz */
    OB_SAMPLE_RATE_8_KHZ     = 13, /**< 8KHz */
    OB_SAMPLE_RATE_16_KHZ    = 14, /**< 16KHz */
    OB_SAMPLE_RATE_32_KHZ    = 15, /**< 32Hz */
    OB_SAMPLE_RATE_400_HZ    = 16, /**< 400Hz*/
    OB_SAMPLE_RATE_800_HZ    = 17, /**< 800Hz*/
    OB_SAMPLE_RATE_300_HZ    = 18, /**< 300Hz*/
    OB_SAMPLE_RATE_600_HZ    = 19, /**< 600Hz*/
} OBIMUSampleRate,
    OBGyroSampleRate, ob_gyro_sample_rate, OBAccelSampleRate, ob_accel_sample_rate, OBMagSampleRate, ob_mag_sample_rate,
    OBMagEncoderSampleRate, ob_mag_encoder_sample_rate, OB_SAMPLE_RATE;

/**
 * @brief Enumeration of gyroscope ranges
 */
typedef enum {
    OB_GYRO_FS_UNKNOWN = -1,
    OB_GYRO_FS_16dps   = 1,  /**< 16 degrees per second */
    OB_GYRO_FS_31dps   = 2,  /**< 31 degrees per second */
    OB_GYRO_FS_62dps   = 3,  /**< 62 degrees per second */
    OB_GYRO_FS_125dps  = 4,  /**< 125 degrees per second */
    OB_GYRO_FS_250dps  = 5,  /**< 250 degrees per second */
    OB_GYRO_FS_500dps  = 6,  /**< 500 degrees per second */
    OB_GYRO_FS_1000dps = 7,  /**< 1000 degrees per second */
    OB_GYRO_FS_2000dps = 8,  /**< 2000 degrees per second */
    OB_GYRO_FS_400dps  = 9,  /**< 400 degrees per second */
    OB_GYRO_FS_800dps  = 10, /**< 800 degrees per second */
} OBGyroFullScaleRange,
    ob_gyro_full_scale_range, OB_GYRO_FULL_SCALE_RANGE;

/**
 * @brief Enumeration of accelerometer ranges
 */
typedef enum {
    OB_ACCEL_FS_UNKNOWN = -1,
    OB_ACCEL_FS_2g      = 1, /**< 1x the acceleration of gravity */
    OB_ACCEL_FS_4g      = 2, /**< 4x the acceleration of gravity */
    OB_ACCEL_FS_8g      = 3, /**< 8x the acceleration of gravity */
    OB_ACCEL_FS_16g     = 4, /**< 16x the acceleration of gravity */
    OB_ACCEL_FS_3g      = 5, /**< 3x the acceleration of gravity */
    OB_ACCEL_FS_6g      = 6, /**< 6x the acceleration of gravity */
    OB_ACCEL_FS_12g     = 7, /**< 12x the acceleration of gravity */
    OB_ACCEL_FS_24g     = 8, /**< 24x the acceleration of gravity */
} OBAccelFullScaleRange,
    ob_accel_full_scale_range, OB_ACCEL_FULL_SCALE_RANGE;

typedef enum
{
    OB_MAG_FS_UNKNOWN = -1,
    OB_MAG_FS_4G      = 1,   /**< 4 Gauss */
    OB_MAG_FS_8G      = 2,   /**< 8 Gauss */
    OB_MAG_FS_12G     = 3,   /**< 12 Gauss */
    OB_MAG_FS_16G     = 4,   /**< 16 Gauss */
    OB_MAG_FS_20G     = 5,   /**< 20 Gauss */
}OBMagFullScaleRange,
    ob_mag_full_scale_range, OB_MAG_FULL_SCALE_RANGE;

/**
 * @brief Data structures for accelerometers and gyroscopes
 */
typedef struct {
    float x;  ///< X-direction component
    float y;  ///< Y-direction component
    float z;  ///< Z-direction component
} OBAccelValue, OBGyroValue, OBMagValue, OBFloat3D, ob_accel_value, ob_gyro_value, ob_mag_value, ob_float_3d;

/**
 * @brief Data structure for a magnetic angle encoder (e.g. MT6826S) frame.
 *
 * Carried by an @ref OB_FRAME_MAG_ENCODER frame; the frame data buffer is exactly one of these structs.
 */
typedef struct {
    float    angleDegree; /**< Angle converted to degrees, range [0, 360) */
    uint8_t  status;      /**< Status bits: bit0 overspeed, bit1 weak magnetic field, bit2 undervoltage */
    uint8_t  reserved[3];
    uint64_t timestampUs; /**< Device timestamp of the sample, microseconds (CLOCK_MONOTONIC) */
} OBMagEncoderFrameData, ob_mag_encoder_frame_data;

/**
 * @brief Data structures for LiDAR scan rate
 */
typedef enum {
    OB_LIDAR_SCAN_UNKNOWN = 0,
    OB_LIDAR_SCAN_5HZ     = 1,
    OB_LIDAR_SCAN_10HZ    = 2,
    OB_LIDAR_SCAN_15HZ    = 3,
    OB_LIDAR_SCAN_20HZ    = 4,
    OB_LIDAR_SCAN_25HZ    = 5,
    OB_LIDAR_SCAN_30HZ    = 6,
    OB_LIDAR_SCAN_40HZ    = 7,
} OBLiDARScanRate,
    ob_lidar_scan_rate, OB_LIDAR_SCAN_RATE;

/**
 * @brief Device state
 */
typedef uint64_t OBDeviceState, ob_device_state;

/**
 * @brief Pipeline issue location flags observed during streaming.
 */
typedef enum {
    OB_PIPELINE_ISSUE_NONE   = 0x00, /**< No issue observed */
    OB_PIPELINE_ISSUE_SDK    = 0x01, /**< Issue observed in SDK */
    OB_PIPELINE_ISSUE_DRIVER = 0x02, /**< Issue observed in driver */
    OB_PIPELINE_ISSUE_FW     = 0x04, /**< Issue observed in device firmware */
    OB_PIPELINE_ISSUE_HW     = 0x08, /**< Issue observed in device hardware */
} OBPipelineIssue,
    ob_pipeline_issue;

/**
 * @brief SDK-defined pipeline status bits observed during streaming.
 */
#define OB_SDK_STATUS_FRAME_DROP_DATA (1ULL << 0)      /**< Frame dropped due to data error */
#define OB_SDK_STATUS_FRAME_DROP_TIMESTAMP (1ULL << 1) /**< Frame dropped due to timestamp error */
#define OB_SDK_STATUS_FRAME_DROP_MATCH (1ULL << 2)     /**< Frame dropped due to aggregation match failure */
#define OB_SDK_STATUS_FRAME_QUEUE_OVERFLOW (1ULL << 3) /**< Frame dropped due to queue overflow */
#define OB_SDK_STATUS_FRAME_WAIT_TIMEOUT (1ULL << 4)   /**< Wait for frame timeout */
#define OB_SDK_STATUS_STREAM_NO_FRAME (1ULL << 5)      /**< A stream has not received any frame for a prolonged period */

/**
 * @brief Pipeline status observed during streaming.
 */
typedef struct {
    OBPipelineIssue issue;       /**< Issue location flags */
    uint64_t        sdkStatus;   /**< SDK-defined bitmask composed of OB_SDK_STATUS_* macros */
    uint64_t        devStatus;   /**< Device-specific diagnostic bits (not for application logic) */
    uint64_t        drvStatus;   /**< Driver-specific diagnostic bits (not for application logic) */
    uint64_t        reserved[3]; /**< Reserved for future use */
} OBPipelineStatus, ob_pipeline_status;

/**
 * @brief Temperature parameters of the device (unit: Celsius)
 */
typedef struct {
    float cpuTemp;         ///< CPU temperature
    float irTemp;          ///< IR temperature
    float ldmTemp;         ///< Laser temperature
    float mainBoardTemp;   ///< Motherboard temperature
    float tecTemp;         ///< TEC temperature
    float imuTemp;         ///< IMU temperature
    float rgbTemp;         ///< RGB temperature
    float irLeftTemp;      ///< Left IR temperature
    float irRightTemp;     ///< Right IR temperature
    float chipTopTemp;     ///< MX6600 top temperature
    float chipBottomTemp;  ///< MX6600 bottom temperature
} OBDeviceTemperature, ob_device_temperature, DEVICE_TEMPERATURE;

/**
 * @brief TF card status and capacity information
 */
typedef struct {
    uint32_t tfCardStatus;    ///< 0: removed, 1: inserted
    float    totalCapacity;   ///< TF total capacity in GB
    float    remainCapacity;  ///< TF remaining capacity in GB
} OBTFCardCapacity, ob_tf_card_capacity, TF_CARD_CAPACITY;

/**
 * @brief Enumeration for depth crop modes
 */
typedef enum {
    DEPTH_CROPPING_MODE_AUTO  = 0, /**< Automatic mode */
    DEPTH_CROPPING_MODE_CLOSE = 1, /**< Close crop */
    DEPTH_CROPPING_MODE_OPEN  = 2, /**< Open crop */
} OBDepthCroppingMode,
    ob_depth_cropping_mode, OB_DEPTH_CROPPING_MODE;

/**
 * @brief Enumeration for device types
 */
typedef enum {
    OB_DEVICE_TYPE_UNKNOWN               = -1, /**< Unknown device type */
    OB_STRUCTURED_LIGHT_MONOCULAR_CAMERA = 0,  /**< Monocular structured light camera */
    OB_STRUCTURED_LIGHT_BINOCULAR_CAMERA = 1,  /**< Binocular structured light camera */
    OB_TOF_CAMERA                        = 2,  /**< Time-of-flight camera */
} OBDeviceType,
    ob_device_type, OB_DEVICE_TYPE;

/**
 * @brief Enumeration for types of media to record or playback
 */
typedef enum {
    OB_MEDIA_COLOR_STREAM    = 1,   /**< Color stream */
    OB_MEDIA_DEPTH_STREAM    = 2,   /**< Depth stream */
    OB_MEDIA_IR_STREAM       = 4,   /**< Infrared stream */
    OB_MEDIA_GYRO_STREAM     = 8,   /**< Gyroscope stream */
    OB_MEDIA_ACCEL_STREAM    = 16,  /**< Accelerometer stream */
    OB_MEDIA_CAMERA_PARAM    = 32,  /**< Camera parameter */
    OB_MEDIA_DEVICE_INFO     = 64,  /**< Device information */
    OB_MEDIA_STREAM_INFO     = 128, /**< Stream information */
    OB_MEDIA_IR_LEFT_STREAM  = 256, /**< Left infrared stream */
    OB_MEDIA_IR_RIGHT_STREAM = 512, /**< Right infrared stream */

    OB_MEDIA_ALL = OB_MEDIA_COLOR_STREAM | OB_MEDIA_DEPTH_STREAM | OB_MEDIA_IR_STREAM | OB_MEDIA_GYRO_STREAM | OB_MEDIA_ACCEL_STREAM | OB_MEDIA_CAMERA_PARAM
                   | OB_MEDIA_DEVICE_INFO | OB_MEDIA_STREAM_INFO | OB_MEDIA_IR_LEFT_STREAM | OB_MEDIA_IR_RIGHT_STREAM, /**< All media data types */
} OBMediaType,
    ob_media_type, OB_MEDIA_TYPE;

/**
 * @brief Enumeration for record playback status
 */
typedef enum {
    OB_MEDIA_BEGIN = 0, /**< Begin */
    OB_MEDIA_PAUSE,     /**< Pause */
    OB_MEDIA_RESUME,    /**< Resume */
    OB_MEDIA_END,       /**< End */
} OBMediaState,
    ob_media_state, OB_MEDIA_STATE_EM;

/**
 * @brief Enumeration for depth precision levels
 * @attention The depth precision level does not completely determine the depth unit and real precision, and the influence of the data packaging format needs to
 * be considered. The specific unit can be obtained through getValueScale() of DepthFrame
 */
typedef enum {
    OB_PRECISION_1MM,   /**< 1mm */
    OB_PRECISION_0MM8,  /**< 0.8mm */
    OB_PRECISION_0MM4,  /**< 0.4mm */
    OB_PRECISION_0MM1,  /**< 0.1mm */
    OB_PRECISION_0MM2,  /**< 0.2mm */
    OB_PRECISION_0MM5,  /**< 0.5mm */
    OB_PRECISION_0MM05, /**< 0.05mm */
    OB_PRECISION_UNKNOWN,
    OB_PRECISION_COUNT,
} OBDepthPrecisionLevel,
    ob_depth_precision_level, OB_DEPTH_PRECISION_LEVEL, OBDepthUnit, ob_depth_unit;

/**
 * @brief disparity parameters for disparity based camera
 *
 */
typedef struct {
    double  zpd;           // the distance to calib plane
    double  zpps;          // zpps=z0/fx
    float   baseline;      // baseline length, for monocular camera,it means the distance of laser to the center of IR-CMOS
    double  fx;            // focus
    uint8_t bitSize;       // disparity bit size (raw disp bit size, for example: MX6000 is 12, MX6600 is 14)
    float   unit;          // reference units: unit=10 denote 1cm; unit=1 denote 1mm; unit=0.5 denote 0.5mm; and so on
    float   minDisparity;  // dual disparity coefficient
    uint8_t packMode;      // data pack mode
    float   dispOffset;    // disparity offset, actual disp=chip disp + disp_offset
    int32_t invalidDisp;   // invalid disparity, usually is 0, dual IR add a auxiliary value.
    int32_t dispIntPlace;  // disp integer digits, default is 8, Gemini2 XL is 10
    uint8_t isDualCamera;  // 0 monocular camera, 1 dual camera
} OBDisparityParam, ob_disparity_param;

/**
 * @brief Enumeration for TOF filter scene ranges
 */
typedef enum {
    OB_TOF_FILTER_RANGE_CLOSE  = 0,   /**< Close range */
    OB_TOF_FILTER_RANGE_MIDDLE = 1,   /**< Middle range */
    OB_TOF_FILTER_RANGE_LONG   = 2,   /**< Long range */
    OB_TOF_FILTER_RANGE_DEBUG  = 100, /**< Debug range */
} OBTofFilterRange,
    ob_tof_filter_range, TOF_FILTER_RANGE;
/**
 * @brief 3D point structure in the SDK
 */
typedef struct {
    float x;  ///< X coordinate
    float y;  ///< Y coordinate
    float z;  ///< Z coordinate
} OBPoint, ob_point, OBPoint3f, ob_point3f;

/**
 * @brief 2D point structure in the SDK
 */
typedef struct {
    float x;  ///< X coordinate
    float y;  ///< Y coordinate
} OBPoint2f, ob_point2f;

typedef struct {
    float *xTable;  ///< table used to compute X coordinate
    float *yTable;  ///< table used to compute Y coordinate
    int    width;   ///< width of x and y tables
    int    height;  ///< height of x and y tables
} OBXYTables, ob_xy_tables;

/**
 * @brief 3D point structure with color information
 */
typedef struct {
    float x;  ///< X coordinate
    float y;  ///< Y coordinate
    float z;  ///< Z coordinate
    float r;  ///< Red channel component
    float g;  ///< Green channel component
    float b;  ///< Blue channel component
} OBColorPoint, ob_color_point;

/**
 * @brief 3D point structure with LiDAR information
 */
typedef struct {
    float    angle;      ///< angle, unit: degrees
    float    distance;   ///< distance, unit: mm
    uint16_t intensity;  ///< intensity, 0~2000
} OBLiDARScanPoint, ob_lidar_scan_point;

/**
 * @brief 3D point structure with LiDAR information
 */
typedef struct {
    float   x;             ///< X coordinate, unit mm
    float   y;             ///< Y coordinate, unit mm
    float   z;             ///< Z coordinate, unit mm
    uint8_t reflectivity;  ///< reflectivity
    uint8_t tag;           ///< point state
} OBLiDARPoint, ob_lidar_point;

/**
 * @brief 3D point structure with LiDAR information
 */
typedef struct {
    float   distance;      ///< distance, unit: mm
    float   theta;         ///< azimuth angle, unit: degrees
    float   phi;           ///< zenith angle, unit: degrees
    uint8_t reflectivity;  ///< reflectivity
    uint8_t tag;           ///< tag
} OBLiDARSpherePoint, ob_lidar_sphere_point;

/**
 * @brief Compression mode
 */
typedef enum {
    OB_COMPRESSION_LOSSLESS = 0, /**< Lossless compression mode */
    OB_COMPRESSION_LOSSY    = 1, /**< Lossy compression mode */
} OBCompressionMode,
    ob_compression_mode, OB_COMPRESSION_MODE;

/**
 * Compression Params
 */
typedef struct {
    /**
     * Lossy compression threshold, range [0~255], recommended value is 9, the higher the threshold, the higher the compression ratio.
     */
    int threshold;
} OBCompressionParams, ob_compression_params, OB_COMPRESSION_PARAMS;

/**
 * @brief TOF Exposure Threshold
 */
typedef struct {
    int32_t upper;  ///< Upper threshold, unit: ms
    int32_t lower;  ///< Lower threshold, unit: ms
} OBTofExposureThresholdControl, ob_tof_exposure_threshold_control, TOF_EXPOSURE_THRESHOLD_CONTROL;

/**
 * @brief Sync mode
 * @deprecated This define is deprecated, please use @ref ob_multi_device_sync_mode instead
 */
typedef enum {
    /**
     * @brief Close synchronize mode
     * @brief Single device, neither process input trigger signal nor output trigger signal
     * @brief Each Sensor in a single device automatically triggers
     */
    OB_SYNC_MODE_CLOSE = 0x00,

    /**
     * @brief Standalone synchronize mode
     * @brief Single device, neither process input trigger signal nor output trigger signal
     * @brief Inside single device, RGB as Major sensor: RGB -> IR/Depth/TOF
     */
    OB_SYNC_MODE_STANDALONE = 0x01,

    /**
     * @brief Primary synchronize mode
     * @brief Primary device. Ignore process input trigger signal, only output trigger signal to secondary devices.
     * @brief Inside single device, RGB as Major sensor: RGB -> IR/Depth/TOF
     */
    OB_SYNC_MODE_PRIMARY = 0x02,

    /**
     * @brief Secondary synchronize mode
     * @brief Secondary device. Both process input trigger signal and output trigger signal to other devices.
     * @brief Different sensors in a single devices receive trigger signals respectively: ext trigger -> RGB && ext trigger -> IR/Depth/TOF
     *
     * @attention With the current Gemini 2 device set to this mode, each Sensor receives the first external trigger signal
     *     after the stream is turned on and starts timing self-triggering at the set frame rate until the stream is turned off
     */
    OB_SYNC_MODE_SECONDARY = 0x03,

    /**
     * @brief MCU Primary synchronize mode
     * @brief Primary device. Ignore process input trigger signal, only output trigger signal to secondary devices.
     * @brief Inside device, MCU is the primary signal source:  MCU -> RGB && MCU -> IR/Depth/TOF
     */
    OB_SYNC_MODE_PRIMARY_MCU_TRIGGER = 0x04,

    /**
     * @brief IR Primary synchronize mode
     * @brief Primary device. Ignore process input trigger signal, only output trigger signal to secondary devices.
     * @brief Inside device, IR is the primary signal source: IR/Depth/TOF -> RGB
     */
    OB_SYNC_MODE_PRIMARY_IR_TRIGGER = 0x05,

    /**
     * @brief Software trigger synchronize mode
     * @brief Host, triggered by software control (receive the upper computer command trigger), at the same time to the trunk output trigger signal
     * @brief Different sensors in a single machine receive trigger signals respectively: soft trigger -> RGB && soft trigger -> IR/Depth/TOF
     *
     * @attention Support product: Gemini2
     */
    OB_SYNC_MODE_PRIMARY_SOFT_TRIGGER = 0x06,

    /**
     * @brief Software trigger synchronize mode as secondary device
     * @brief The slave receives the external trigger signal (the external trigger signal comes from the soft trigger host) and outputs the trigger signal to
     * the external relay.
     * @brief Different sensors in a single machine receive trigger signals respectively: ext trigger -> RGB && ext  trigger -> IR/Depth/TOF
     */
    OB_SYNC_MODE_SECONDARY_SOFT_TRIGGER = 0x07,

    /**
     * @brief IR and IMU sync signal
     */
    OB_SYNC_MODE_IR_IMU_SYNC = 0x08,

    /**
     * @brief Unknown type
     */
    OB_SYNC_MODE_UNKNOWN = 0xff,

} OBSyncMode,
    ob_sync_mode, OB_SYNC_MODE;

/**
 * @brief Device synchronization configuration
 * @deprecated This structure is deprecated, please use @ref ob_multi_device_sync_config instead
 */
typedef struct {
    /**
     * @brief Device synchronize mode
     */
    OBSyncMode syncMode;

    /**
     * @brief IR Trigger signal input delay: Used to configure the delay between the IR/Depth/TOF Sensor receiving the trigger signal and starting exposure,
     * Unit: microsecond
     *
     * @attention This parameter is invalid when the synchronization MODE is set to @ref OB_SYNC_MODE_PRIMARY_IR_TRIGGER
     */
    uint16_t irTriggerSignalInDelay;

    /**
     * @brief RGB trigger signal input delay is used to configure the delay from the time when an RGB Sensor receives the trigger signal to the time when the
     * exposure starts. Unit: microsecond
     *
     * @attention This parameter is invalid when the synchronization MODE is set to @ref OB_SYNC_MODE_PRIMARY
     */
    uint16_t rgbTriggerSignalInDelay;

    /**
     * @brief Device trigger signal output delay, used to control the delay configuration of the host device to output trigger signals or the slave device to
     * output trigger signals. Unit: microsecond
     *
     * @attention This parameter is invalid when the synchronization MODE is set to @ref OB_SYNC_MODE_CLOSE or @ref OB_SYNC_MODE_STANDALONE
     */
    uint16_t deviceTriggerSignalOutDelay;

    /**
     * @brief The device trigger signal output polarity is used to control the polarity configuration of the trigger signal output from the host device or the
     * trigger signal output from the slave device
     * @brief 0: forward pulse; 1: negative pulse
     *
     * @attention This parameter is invalid when the synchronization MODE is set to @ref OB_SYNC_MODE_CLOSE or @ref OB_SYNC_MODE_STANDALONE
     */
    uint16_t deviceTriggerSignalOutPolarity;

    /**
     * @brief MCU trigger frequency, used to configure the output frequency of MCU trigger signal in MCU master mode, unit: Hz
     * @brief This configuration will directly affect the image output frame rate of the Sensor. Unit: FPS (frames per second)
     *
     * @attention This parameter is invalid only when the synchronization MODE is set to @ref OB_SYNC_MODE_PRIMARY_MCU_TRIGGER
     */
    uint16_t mcuTriggerFrequency;

    /**
     * @brief Device number. Users can mark the device with this number
     */
    uint16_t deviceId;

} OBDeviceSyncConfig, ob_device_sync_config, OB_DEVICE_SYNC_CONFIG;

/**
 * @brief Preset tag
 */
typedef enum {
    OB_DEVICE_DEPTH_WORK_MODE = 0,
    OB_CUSTOM_DEPTH_WORK_MODE = 1,
} OBDepthWorkModeTag,
    ob_depth_work_mode_tag;

/**
 * @brief Depth work mode
 */
typedef struct {
    /**
     * @brief Checksum of work mode
     */
    uint8_t checksum[16];

    /**
     * @brief Name of work mode
     */
    char name[32];
    /**
     * @brief Preset tag
     */
    OBDepthWorkModeTag tag;

} OBDepthWorkMode, ob_depth_work_mode;

/**
 * @brief SequenceId fliter list item
 */
typedef struct {
    int  sequenceSelectId;
    char name[8];
} OBSequenceIdItem, ob_sequence_id_item;

/**
 * @brief Hole fillig mode
 */
typedef enum {
    OB_HOLE_FILL_TOP     = 0,
    OB_HOLE_FILL_NEAREST = 1,  // "max" means farest for depth, and nearest for disparity; FILL_NEAREST
    OB_HOLE_FILL_FAREST  = 2,  // FILL_FAREST
} OBHoleFillingMode,
    ob_hole_filling_mode;

typedef struct {
    uint8_t radius;  // window_size
} OBSpatialFastFilterParams, ob_spatial_fast_filter_params;

typedef struct {
    uint8_t  radius;     // window_size
    uint8_t  magnitude;  // magnitude
    uint16_t disp_diff;  // smooth_delta
} OBSpatialModerateFilterParams, ob_spatial_moderate_filter_params;

typedef struct {
    uint8_t  magnitude;  // magnitude
    float    alpha;      // smooth_alpha
    uint16_t disp_diff;  // smooth_delta
    uint16_t radius;     // hole_fill
} OBSpatialAdvancedFilterParams, ob_spatial_advanced_filter_params;

typedef enum OB_EDGE_NOISE_REMOVAL_TYPE {
    OB_MG_FILTER  = 0,
    OB_MGH_FILTER = 1,  // horizontal MG
    OB_MGA_FILTER = 2,  // asym MG
    OB_MGC_FILTER = 3,
} OBEdgeNoiseRemovalType,
    ob_edge_noise_removal_type;

/**
 * @brief Denoising method
 */
typedef enum OB_DDO_NOISE_REMOVAL_TYPE {
    OB_NR_LUT     = 0,  // SPLIT
    OB_NR_OVERALL = 1,  // NON_SPLIT
} OBDDONoiseRemovalType,
    ob_ddo_noise_removal_type;

typedef struct {
    uint16_t              max_size;
    uint16_t              disp_diff;
    OBDDONoiseRemovalType type;
} OBNoiseRemovalFilterParams, ob_noise_removal_filter_params;

typedef struct {
    int      margin_x_th;       ///< Horizontal threshold settings
    int      margin_y_th;       ///< Vertical threshold settings
    int      limit_x_th;        ///< Maximum horizontal threshold
    int      limit_y_th;        ///< Maximum vertical threshold
    uint32_t width;             ///< Image width
    uint32_t height;            ///< Image height
    bool     enable_direction;  ///< Set to true for horizontal and vertical, false for horizontal only
} OBEdgeNoiseRemovalFilterParams, ob_edge_noise_removal_filter_params;

/**
 * @brief Configuration parameters for the MGC noise removal filter
 */
typedef struct {
    int      max_width_left;   ///< Left chamfer threshold settings
    int      max_width_right;  ///< Right chamfer threshold settings
    int      max_radius;       ///< Chamfer radius threshold settings
    int      margin_x_th;      ///< Horizontal threshold settings
    int      margin_y_th;      ///< Vertical threshold settings
    int      limit_x_th;       ///< Maximum horizontal threshold
    int      limit_y_th;       ///< Maximum vertical threshold
    uint32_t width;            ///< Depth map width the above parameters correspond to
    uint32_t height;           ///< Depth map height the above parameters correspond to
} OBMgcNoiseRemovalFilterParams, ob_mgc_noise_removal_filter_params;

/**
 * @brief Configuration parameters for the LUT noise removal filter
 */
typedef struct {
    uint16_t max_lut[16];  ///< LUT max size of noise pixels (4x4 LUT, 16 entries total)
    uint16_t min_diff;     ///< Difference threshold between neighbor pixels
    uint32_t width;        ///< Depth map width the above parameters correspond to
    uint32_t height;       ///< Depth map height the above parameters correspond to
} OBLutNoiseRemovalFilterParams, ob_lut_noise_removal_filter_params;

/**
 * @brief Control command protocol version number
 */
typedef struct {
    /**
     * @brief Major version number
     */
    uint8_t major;

    /**
     * @brief Minor version number
     */
    uint8_t minor;

    /**
     * @brief Patch version number
     */
    uint8_t patch;
} OBProtocolVersion, ob_protocol_version;

/**
 * @brief Command version associated with property id
 */
typedef enum {
    OB_CMD_VERSION_V0 = (uint16_t)0,  ///< Version 1.0
    OB_CMD_VERSION_V1 = (uint16_t)1,  ///< Version 2.0
    OB_CMD_VERSION_V2 = (uint16_t)2,  ///< Version 3.0
    OB_CMD_VERSION_V3 = (uint16_t)3,  ///< Version 4.0

    OB_CMD_VERSION_NOVERSION = (uint16_t)0xfffe,
    OB_CMD_VERSION_INVALID   = (uint16_t)0xffff,  ///< Invalid version
} OB_CMD_VERSION,
    OBCmdVersion, ob_cmd_version;

/**
 * @brief IP address configuration for network devices (IPv4), used with property OB_STRUCT_DEVICE_IP_ADDR_CONFIG.
 *
 * @note Device support:
 *   - Femto Mega / Femto Mega I: only this structure is supported.
 *   - Gemini 335Le / Gemini 435Le with older firmware: only this structure is supported.
 *   - Gemini 335Le / Gemini 435Le with newer firmware: both this structure and @ref OBNetIpConfigV2 are supported;
 *     it is recommended to use @ref OBNetIpConfigV2 (property OB_STRUCT_DEVICE_IP_ADDR_CONFIG_V2) instead.
 *
 * @note How to choose between OBNetIpConfig and OBNetIpConfigV2:
 *   First check whether OB_STRUCT_DEVICE_IP_ADDR_CONFIG_V2 is supported by the device. If yes, use @ref OBNetIpConfigV2;
 *   otherwise fall back to this structure.
 *   Example:
 *   @code
 *   bool v2Supported = ob_device_is_property_supported(dev, OB_STRUCT_DEVICE_IP_ADDR_CONFIG_V2,
 *                                                       OB_PERMISSION_READ_WRITE, &error);
 *   if(v2Supported) {
 *       // Use OBNetIpConfigV2 with OB_STRUCT_DEVICE_IP_ADDR_CONFIG_V2
 *   } else {
 *       // Use OBNetIpConfig with OB_STRUCT_DEVICE_IP_ADDR_CONFIG
 *   }
 *   @endcode
 */
typedef struct {
    /**
     * @brief DHCP status
     *
     * @note 0: static IP; 1: DHCP
     */
    uint16_t dhcp;

    /**
     * @brief IP address (IPv4, big endian: 192.168.1.10, address[0] = 192, address[1] = 168, address[2] = 1, address[3] = 10)
     */
    uint8_t address[4];

    /**
     * @brief Subnet mask (big endian)
     */
    uint8_t mask[4];

    /**
     * @brief Gateway (big endian)
     */
    uint8_t gateway[4];
} OBNetIpConfig, ob_net_ip_config, DEVICE_IP_ADDR_CONFIG;

#define OBDeviceIpAddrConfig OBNetIpConfig
#define ob_device_ip_addr_config OBNetIpConfig

// IP bit masks
#define OB_NET_IP_FLAG_DHCP (0x01u)
#define OB_NET_IP_FLAG_PERSISTENT (0x02u)

/**
 * @brief IP address configuration v2 for network devices (IPv4), used with property OB_STRUCT_DEVICE_IP_ADDR_CONFIG_V2.
 *
 * @note This is the recommended structure for Gemini 335Le / Gemini 435Le devices with newer firmware.
 *       It extends @ref OBNetIpConfig by replacing the single @c dhcp field with a @c flags bitmask that supports
 *       both DHCP mode and Persistent IP mode.
 *
 * @note Device support:
 *   - Femto Mega / Femto Mega I: NOT supported; use @ref OBNetIpConfig instead.
 *   - Gemini 335Le / Gemini 435Le with older firmware: NOT supported; use @ref OBNetIpConfig instead.
 *   - Gemini 335Le / Gemini 435Le with newer firmware: supported and recommended.
 *
 * @note Before using this structure, verify support at runtime:
 *   @code
 *   bool v2Supported = ob_device_is_property_supported(dev, OB_STRUCT_DEVICE_IP_ADDR_CONFIG_V2,
 *                                                       OB_PERMISSION_READ_WRITE, &error);
 *   @endcode
 */
typedef struct {
    uint16_t flags;      ///< IP configuration mode flags
                         ///< bit0: DHCP enable (1=on, 0=off)
                         ///< bit1: Persistent IP enable (1=on, 0=off)
                         ///< bit[2:15]: reserved, must be 0
    uint8_t address[4];  ///< IP address (IPv4, big-endian, e.g. 192.168.1.1 -> address[0]=192)
    uint8_t mask[4];     ///< Subnet mask (big-endian)
    uint8_t gateway[4];  ///< Gateway (big-endian)
} OBNetIpConfigV2, ob_net_ip_config_v2, DEVICE_IP_ADDR_CONFIG_V2;

/**
 * @brief Device communication mode
 */
typedef enum {
    OB_COMM_USB = 0x00,  ///< USB
    OB_COMM_NET = 0x01,  ///< Ethernet
} OBCommunicationType,
    ob_communication_type, OB_COMMUNICATION_TYPE;

/**
 * @brief USB power status
 */
typedef enum {
    OB_USB_POWER_NO_PLUGIN = 0,  ///< No plugin
    OB_USB_POWER_5V_0A9    = 1,  ///< 5V/0.9A
    OB_USB_POWER_5V_1A5    = 2,  ///< 5V/1.5A
    OB_USB_POWER_5V_3A0    = 3,  ///< 5V/3.0A
} OBUSBPowerState,
    ob_usb_power_state;

/**
 * @brief DC power status
 */
typedef enum {
    OB_DC_POWER_NO_PLUGIN = 0,  ///< No plugin
    OB_DC_POWER_PLUGIN    = 1,  ///< Plugin
} OBDCPowerState,
    ob_dc_power_state;

/**
 * @brief Rotate degree
 */
typedef enum {
    OB_ROTATE_DEGREE_0   = 0,    ///< Rotate 0
    OB_ROTATE_DEGREE_90  = 90,   ///< Rotate 90
    OB_ROTATE_DEGREE_180 = 180,  ///< Rotate 180
    OB_ROTATE_DEGREE_270 = 270,  ///< Rotate 270
} ob_rotate_degree_type,
    OBRotateDegreeType;

/**
 * @brief Power line frequency mode, for color camera anti-flicker configuration
 */
typedef enum {
    OB_POWER_LINE_FREQ_MODE_CLOSE = 0,  ///< Close
    OB_POWER_LINE_FREQ_MODE_50HZ  = 1,  ///< 50Hz
    OB_POWER_LINE_FREQ_MODE_60HZ  = 2,  ///< 60Hz
    OB_POWER_LINE_FREQ_MODE_AUTO  = 3,   ///< auto
} ob_power_line_freq_mode,
    OBPowerLineFreqMode;

/**
 * @brief Frame aggregate output mode
 */
typedef enum {
    /**
     * @brief Only FrameSet that contains all types of data frames will be output
     */
    OB_FRAME_AGGREGATE_OUTPUT_ALL_TYPE_FRAME_REQUIRE = 0,

    /**
     * @brief Color Frame Require output mode
     * @brief Suitable for Color using H264, H265 and other inter-frame encoding format open stream
     *
     * @attention In this mode, the user may return null when getting a non-Color type data frame from the acquired FrameSet
     */
    OB_FRAME_AGGREGATE_OUTPUT_COLOR_FRAME_REQUIRE,

    /**
     * @brief FrameSet for any case will be output
     *
     * @attention In this mode, the user may return null when getting the specified type of data frame from the acquired FrameSet
     */
    OB_FRAME_AGGREGATE_OUTPUT_ANY_SITUATION,
    /**
     * @brief Disable Frame Aggreate
     *
     * @attention In this mode, All types of data frames will output independently.
     */
    OB_FRAME_AGGREGATE_OUTPUT_DISABLE,
} OB_FRAME_AGGREGATE_OUTPUT_MODE,
    OBFrameAggregateOutputMode, ob_frame_aggregate_output_mode;
#define OB_FRAME_AGGREGATE_OUTPUT_FULL_FRAME_REQUIRE OB_FRAME_AGGREGATE_OUTPUT_ALL_TYPE_FRAME_REQUIRE

/**
 * @brief Enumeration of point cloud coordinate system types
 */
typedef enum {
    OB_LEFT_HAND_COORDINATE_SYSTEM  = 0,
    OB_RIGHT_HAND_COORDINATE_SYSTEM = 1,
} OB_COORDINATE_SYSTEM_TYPE,
    OBCoordinateSystemType, ob_coordinate_system_type;

/**
 * @brief Enumeration of device development modes
 */
typedef enum {
    /**
     * @brief User mode (default mode), which provides full camera device functionality
     */
    OB_USER_MODE = 0,

    /**
     * @brief Developer mode, which allows developers to access the operating system and software/hardware resources on the device directly
     */
    OB_DEVELOPER_MODE = 1,
} OB_DEVICE_DEVELOPMENT_MODE,
    OBDeviceDevelopmentMode, ob_device_development_mode;

/**
 * @brief Color camera preset
 */
typedef enum {
    /**
     * @brief Suitable for standard single-color-temperature lighting environments (e.g., typical indoor white LED or office lighting).
     * This strategy serves as the system's default mode to achieve a balanced and natural white balance effect.
     */
    OB_DEFAULT = 0,

    /**
     * @brief Warm Biased AWB for mixed lighting is designed for mixed illumination combining standard white light and low-CCT sources (warm/yellow/red).
     * This profile applies a controlled warm bias after AWB convergence to reduce blue cast in white-lit regions and deliver a more consistent,
     * warm-leaning appearance in mixed-light scenes.
     */
    OB_WARM_BIASED_AWB = 1,
} OBColorPreset,
    ob_color_preset;

/**
 * @brief The synchronization mode of the device.
 */
typedef enum {

    /**
     * @brief free run mode
     * @brief The device does not synchronize with other devices,
     * @brief The Color and Depth can be set to different frame rates.
     */
    OB_MULTI_DEVICE_SYNC_MODE_FREE_RUN = 1 << 0,

    /**
     * @brief standalone mode
     * @brief The device does not synchronize with other devices.
     * @brief The Color and Depth should be set to same frame rates, the Color and Depth will be synchronized.
     */
    OB_MULTI_DEVICE_SYNC_MODE_STANDALONE = 1 << 1,

    /**
     * @brief primary mode
     * @brief The device is the primary device in the multi-device system, it will output the trigger signal via VSYNC_OUT pin on synchronization port by
     * default.
     * @brief The Color and Depth should be set to same frame rates, the Color and Depth will be synchronized and can be adjusted by @ref
     * OBMultiDeviceSyncConfig::colorDelayUs, @ref OBMultiDeviceSyncConfig::depthDelayUs or @ref OBMultiDeviceSyncConfig::trigger2ImageDelayUs.
     */
    OB_MULTI_DEVICE_SYNC_MODE_PRIMARY = 1 << 2,

    /**
     * @brief secondary mode
     * @brief The device is the secondary device in the multi-device system, it will receive the trigger signal via VSYNC_IN pin on synchronization port. It
     * will out the trigger signal via VSYNC_OUT pin on synchronization port by default.
     * @brief The Color and Depth should be set to same frame rates, the Color and Depth will be synchronized and can be adjusted by @ref
     * OBMultiDeviceSyncConfig::colorDelayUs, @ref OBMultiDeviceSyncConfig::depthDelayUs or @ref OBMultiDeviceSyncConfig::trigger2ImageDelayUs.
     * @brief After starting the stream, the device will wait for the trigger signal to start capturing images, and will stop capturing images when the trigger
     * signal is stopped.
     *
     * @attention The frequency of the trigger signal should be same as the frame rate of the stream profile which is set when starting the stream.
     */
    OB_MULTI_DEVICE_SYNC_MODE_SECONDARY = 1 << 3,

    /**
     * @brief secondary synced mode
     * @brief The device is the secondary device in the multi-device system, it will receive the trigger signal via VSYNC_IN pin on synchronization port. It
     * will out the trigger signal via VSYNC_OUT pin on synchronization port by default.
     * @brief The Color and Depth should be set to same frame rates, the Color and Depth will be synchronized and can be adjusted by @ref
     * OBMultiDeviceSyncConfig::colorDelayUs, @ref OBMultiDeviceSyncConfig::depthDelayUs or @ref OBMultiDeviceSyncConfig::trigger2ImageDelayUs.
     * @brief After starting the stream, the device will be immediately start capturing images, and will adjust the capture time when the trigger signal is
     * received to synchronize with the primary device. If the trigger signal is stopped, the device will still capture images.
     *
     * @attention The frequency of the trigger signal should be same as the frame rate of the stream profile which is set when starting the stream.
     */
    OB_MULTI_DEVICE_SYNC_MODE_SECONDARY_SYNCED = 1 << 4,

    /**
     * @brief software triggering mode
     * @brief The device will start one time image capture after receiving the capture command and will output the trigger signal via VSYNC_OUT pin by default.
     * The capture command can be sent form host by call @ref ob_device_trigger_capture. The number of images captured each time can be set by @ref
     * OBMultiDeviceSyncConfig::framesPerTrigger.
     * @brief The Color and Depth should be set to same frame rates, the Color and Depth will be synchronized and can be adjusted by @ref
     * OBMultiDeviceSyncConfig::colorDelayUs, @ref OBMultiDeviceSyncConfig::depthDelayUs or @ref OBMultiDeviceSyncConfig::trigger2ImageDelayUs.
     *
     * @brief The frequency of the user call @ref ob_device_trigger_capture to send the capture command multiplied by the number of frames per trigger should be
     * less than the frame rate of the stream profile which is set when starting the stream.
     */
    OB_MULTI_DEVICE_SYNC_MODE_SOFTWARE_TRIGGERING = 1 << 5,

    /**
     * @brief hardware triggering mode
     * @brief The device will start one time image capture after receiving the trigger signal via VSYNC_IN pin on synchronization port and will output the
     * trigger signal via VSYNC_OUT pin by default. The number of images captured each time can be set by @ref OBMultiDeviceSyncConfig::framesPerTrigger.
     * @brief The Color and Depth should be set to same frame rates, the Color and Depth will be synchronized and can be adjusted by @ref
     * OBMultiDeviceSyncConfig::colorDelayUs, @ref OBMultiDeviceSyncConfig::depthDelayUs or @ref OBMultiDeviceSyncConfig::trigger2ImageDelayUs.
     *
     * @attention The frequency of the trigger signal multiplied by the number of frames per trigger should be less than the frame rate of the stream profile
     * which is set when starting the stream.
     * @attention The trigger signal input via VSYNC_IN pin on synchronization port should be ouput by other device via VSYNC_OUT pin in hardware triggering
     * mode or software triggering mode.
     * @attention Due to different models may have different signal input requirements, please do not use different models to output trigger
     * signal as input-trigger signal.
     */
    OB_MULTI_DEVICE_SYNC_MODE_HARDWARE_TRIGGERING = 1 << 6,

    /**
     * @brief IR and IMU sync mode
     */
    OB_MULTI_DEVICE_SYNC_MODE_IR_IMU_SYNC = 1 << 7,

    /**
     * @brief The device captures data in software synchronization mode, starting acquisition based on the system time.
     */
    OB_MULTI_DEVICE_SYNC_MODE_SOFTWARE_SYNCED = 1 << 8,

    /**
     * @brief Group actions trigger mode.
     * @note The device waits for a GVCP ACTION_CMD matching the configured action parameters.
     */
    OB_MULTI_DEVICE_SYNC_MODE_GROUP_ACTIONS = 1 << 9,

    /** @brief Time synchronization trigger mode. */
    OB_MULTI_DEVICE_SYNC_MODE_NTP_TRIGGERING = 1 << 10,
} ob_multi_device_sync_mode,
    OBMultiDeviceSyncMode;

/**
 * @brief The synchronization configuration of the device.
 */
typedef struct {
    /**
     * @brief The sync mode of the device.
     */
    OBMultiDeviceSyncMode syncMode;

    /**
     * @brief The delay time of the depth image capture after receiving the capture command or trigger signal in microseconds.
     *
     * @attention This parameter is only valid for some models, please refer to the product manual for details.
     */
    int depthDelayUs;

    /**
     * @brief The delay time of the color image capture after receiving the capture command or trigger signal in microseconds.
     *
     * @attention This parameter is only valid for some models, please refer to the product manual for details.
     */
    int colorDelayUs;

    /**
     * @brief The delay time of the image capture after receiving the capture command or trigger signal in microseconds.
     * @brief The depth and color images are captured synchronously as the product design and can not change the delay between the depth and color images.
     *
     * @attention For Orbbec Astra 2 device, this parameter is valid only when the @ref triggerOutDelayUs is set to 0.
     * @attention This parameter is only valid for some models to replace @ref depthDelayUs and @ref colorDelayUs, please refer to the product manual for
     * details.
     */
    int trigger2ImageDelayUs;

    /**
     * @brief Trigger signal output enable flag.
     * @brief After the trigger signal output is enabled, the trigger signal will be output when the capture command or trigger signal is received. User can
     * adjust the delay time of the trigger signal output by @ref triggerOutDelayUs.
     *
     * @attention For some models, the trigger signal output is always enabled and cannot be disabled.
     * @attention If device is in the @ref OB_MULTI_DEVICE_SYNC_MODE_FREE_RUN or @ref OB_MULTI_DEVICE_SYNC_MODE_STANDALONE mode, the trigger signal output is
     * always disabled. Set this parameter to true will not take effect.
     */
    bool triggerOutEnable;

    /**
     * @brief The delay time of the trigger signal output after receiving the capture command or trigger signal in microseconds.
     *
     * @attention For Orbbec Astra 2 device, only supported -1 and 0. -1 means the trigger signal output delay is automatically adjusted by the device, 0 means
     * the trigger signal output is disabled.
     */
    int triggerOutDelayUs;

    /**
     * @brief The frame number of each stream after each trigger in triggering mode.
     *
     * @attention This parameter is only valid when the triggering mode is set to @ref OB_MULTI_DEVICE_SYNC_MODE_HARDWARE_TRIGGERING or @ref
     * OB_MULTI_DEVICE_SYNC_MODE_SOFTWARE_TRIGGERING.
     * @attention The trigger frequency multiplied by the number of frames per trigger cannot exceed the maximum frame rate of the stream profile which is set
     * when starting the stream.
     */
    int framesPerTrigger;
} ob_multi_device_sync_config, OBMultiDeviceSyncConfig;

/**
 * @brief The timestamp reset configuration of the device.
 *
 */
typedef struct {
    /**
     * @brief Whether to enable the timestamp reset function.
     * @brief If the timestamp reset function is enabled, the timer for calculating the timestamp for output frames will be reset to 0 when the timestamp reset
     * command or timestamp reset signal is received, and one timestamp reset signal will be output via TIMER_SYNC_OUT pin on synchronization port by default.
     * The timestamp reset signal is input via TIMER_SYNC_IN pin on the synchronization port.
     *
     * @attention For some models, the timestamp reset function is always enabled and cannot be disabled.
     */
    bool enable;

    /**
     * @brief The delay time of executing the timestamp reset function after receiving the command or signal in microseconds.
     */
    int timestamp_reset_delay_us;

    /**
     * @brief the timestamp reset signal output enable flag.
     *
     * @attention For some models, the timestamp reset signal output is always enabled and cannot be disabled.
     */
    bool timestamp_reset_signal_output_enable;
} ob_device_timestamp_reset_config, OBDeviceTimestampResetConfig;

/**
 * @brief Baseline calibration parameters
 */
typedef struct {
    /**
     * @brief Baseline length
     */
    float baseline;
    /**
     * @brief Calibration distance
     */
    float zpd;
} BASELINE_CALIBRATION_PARAM, ob_baseline_calibration_param, OBBaselineCalibrationParam;

/**
 * @brief HDR Configuration
 */
typedef struct {

    /**
     * @brief Enable/disable HDR, after enabling HDR, the exposure_1 and gain_1 will be used as the first exposure and gain, and the exposure_2 and gain_2 will
     * be used as the second exposure and gain. The output image will be alternately exposed and gain between the first and second
     * exposure and gain.
     *
     * @attention After enabling HDR, the auto exposure will be disabled.
     */
    uint8_t  enable;
    uint8_t  sequence_name;  ///< Sequence name
    uint32_t exposure_1;     ///< Exposure time 1
    uint32_t gain_1;         ///< Gain 1
    uint32_t exposure_2;     ///< Exposure time 2
    uint32_t gain_2;         ///< Gain 2
} HDR_CONFIG, ob_hdr_config, OBHdrConfig;

/**
 * @brief The rect of the region of interest
 */
typedef struct {
    int16_t x0_left;
    int16_t y0_top;
    int16_t x1_right;
    int16_t y1_bottom;
} AE_ROI, ob_region_of_interest, OBRegionOfInterest;

typedef enum {
    OB_FILTER_CONFIG_VALUE_TYPE_INVALID = -1,
    OB_FILTER_CONFIG_VALUE_TYPE_INT     = 0,
    OB_FILTER_CONFIG_VALUE_TYPE_FLOAT   = 1,
    OB_FILTER_CONFIG_VALUE_TYPE_BOOLEAN = 2,
} OBFilterConfigValueType,
    ob_filter_config_value_type;
/**
 * @brief  Configuration Item for the filter
 */
typedef struct {
    const char             *name;  ///< Name of the configuration item
    OBFilterConfigValueType type;  ///< Value type of the configuration item
    double                  min;   ///< Minimum value casted to double
    double                  max;   ///< Maximum value casted to double
    double                  step;  ///< Step value casted to double
    double                  def;   ///< Default value casted to double
    const char             *desc;  ///< Description of the configuration item
} OBFilterConfigSchemaItem, ob_filter_config_schema_item;

/**
 * @brief Extensible options for activating a private filter instance.
 * @brief Passed to @ref ob_filter_activate_private_ex / @ref ob_priv_filter_activate_ex. New fields must only be
 *        appended at the end. The caller sets @ref struct_size to sizeof(ob_priv_filter_activate_options); the callee
 *        uses it to detect which fields a (possibly older) caller actually provided, keeping the ABI compatible as the
 *        struct grows. This is the single extension point for future activation parameters.
 */
typedef struct ob_priv_filter_activate_options {
    uint32_t    struct_size;        ///< Size of this struct in bytes, set by the caller to sizeof(ob_priv_filter_activate_options).
    const char *model_path;  ///< Path to the inference model file. NULL or empty selects the filter's default model.
}OBPrivFilterActivateOptions, ob_priv_filter_activate_options;

/**
 * @brief struct of serial number
 */
typedef struct {
    char numberStr[16];
} OBDeviceSerialNumber, ob_device_serial_number, OBSerialNumber, ob_serial_number;

/**
 * @brief Disparity offset interleaving configuration
 */
typedef struct {
    uint8_t enable;
    uint8_t offset0;
    uint8_t offset1;
    uint8_t reserved;
} OBDispOffsetConfig, ob_disp_offset_config;

/**
 * @details Defines the original resolution and hardware decimation factor.
 */
typedef struct {
    uint32_t originWidth;   ///< Origin width
    uint32_t originHeight;  ///< Origin height
    uint32_t factor;        ///< Decimation factor
} OBHardwareDecimationConfig, ob_hardware_decimation_config;

/**
 * @details Defines the gain values for RGB channels.
 */
typedef struct {
    uint16_t rGain;  ///< Red Channel Gain
    uint16_t bGain;  ///< Blue Channel Gain
    uint16_t gGain;  ///< Green Channel Gain
} OBAwbGainParams, ob_awb_gain_params;

/**
 * @brief Frame metadata types
 * @brief The frame metadata is a set of meta info generated by the device for current individual frame.
 */
typedef enum {
    /**
     * @brief Timestamp when the frame is captured.
     * @attention Different device models may have different units. It is recommended to use the timestamp related functions to get the timestamp in the
     * correct units.
     */
    OB_FRAME_METADATA_TYPE_TIMESTAMP = 0,

    /**
     * @brief Timestamp in the middle of the capture.
     * @brief Usually is the middle of the exposure time.
     *
     * @attention Different device models may have different units.
     */
    OB_FRAME_METADATA_TYPE_SENSOR_TIMESTAMP = 1,

    /**
     * @brief The number of current frame.
     */
    OB_FRAME_METADATA_TYPE_FRAME_NUMBER = 2,

    /**
     * @brief Auto exposure status
     * @brief If the value is 0, it means the auto exposure is disabled. Otherwise, it means the auto exposure is enabled.
     */
    OB_FRAME_METADATA_TYPE_AUTO_EXPOSURE = 3,

    /**
     * @brief Exposure time
     *
     * @attention Different sensor may have different units. Usually, it is 100us for color sensor and 1us for depth/infrared sensor.
     */
    OB_FRAME_METADATA_TYPE_EXPOSURE = 4,

    /**
     * @brief Gain
     *
     * @attention For some device models, the gain value represents the gain level, not the multiplier.
     */
    OB_FRAME_METADATA_TYPE_GAIN = 5,

    /**
     * @brief Auto white balance status
     * @brief If the value is 0, it means the auto white balance is disabled. Otherwise, it means the auto white balance is enabled.
     */
    OB_FRAME_METADATA_TYPE_AUTO_WHITE_BALANCE = 6,

    /**
     * @brief White balance
     */
    OB_FRAME_METADATA_TYPE_WHITE_BALANCE = 7,

    /**
     * @brief Brightness
     */
    OB_FRAME_METADATA_TYPE_BRIGHTNESS = 8,

    /**
     * @brief Contrast
     */
    OB_FRAME_METADATA_TYPE_CONTRAST = 9,

    /**
     * @brief Saturation
     */
    OB_FRAME_METADATA_TYPE_SATURATION = 10,

    /**
     * @brief Sharpness
     */
    OB_FRAME_METADATA_TYPE_SHARPNESS = 11,

    /**
     * @brief Backlight compensation
     */
    OB_FRAME_METADATA_TYPE_BACKLIGHT_COMPENSATION = 12,

    /**
     * @brief Hue
     */
    OB_FRAME_METADATA_TYPE_HUE = 13,

    /**
     * @brief Gamma
     */
    OB_FRAME_METADATA_TYPE_GAMMA = 14,

    /**
     * @brief Power line frequency
     * @brief For anti-flickering, 0: Close, 1: 50Hz, 2: 60Hz, 3: Auto
     */
    OB_FRAME_METADATA_TYPE_POWER_LINE_FREQUENCY = 15,

    /**
     * @brief Low light compensation
     *
     * @attention The low light compensation is a feature inside the device, and can not manually control it.
     */
    OB_FRAME_METADATA_TYPE_LOW_LIGHT_COMPENSATION = 16,

    /**
     * @brief Manual white balance setting
     */
    OB_FRAME_METADATA_TYPE_MANUAL_WHITE_BALANCE = 17,

    /**
     * @brief Actual frame rate
     * @brief The actual frame rate will be calculated according to the exposure time and other parameters.
     */
    OB_FRAME_METADATA_TYPE_ACTUAL_FRAME_RATE = 18,

    /**
     * @brief Frame rate
     */
    OB_FRAME_METADATA_TYPE_FRAME_RATE = 19,

    /**
     * @brief Left region of interest for the auto exposure Algorithm.
     */
    OB_FRAME_METADATA_TYPE_AE_ROI_LEFT = 20,

    /**
     * @brief Top region of interest for the auto exposure Algorithm.
     */
    OB_FRAME_METADATA_TYPE_AE_ROI_TOP = 21,

    /**
     * @brief Right region of interest for the auto exposure Algorithm.
     */
    OB_FRAME_METADATA_TYPE_AE_ROI_RIGHT = 22,

    /**
     * @brief Bottom region of interest for the auto exposure Algorithm.
     */
    OB_FRAME_METADATA_TYPE_AE_ROI_BOTTOM = 23,

    /**
     * @brief Exposure priority
     */
    OB_FRAME_METADATA_TYPE_EXPOSURE_PRIORITY = 24,

    /**
     * @brief HDR sequence name
     */
    OB_FRAME_METADATA_TYPE_HDR_SEQUENCE_NAME = 25,

    /**
     * @brief HDR sequence size
     */
    OB_FRAME_METADATA_TYPE_HDR_SEQUENCE_SIZE = 26,

    /**
     * @brief HDR sequence index
     */
    OB_FRAME_METADATA_TYPE_HDR_SEQUENCE_INDEX = 27,

    /**
     * @brief Laser power value in mW
     *
     * @attention The laser power value is an approximate estimation.
     */
    OB_FRAME_METADATA_TYPE_LASER_POWER = 28,

    /**
     * @brief Laser power level
     */
    OB_FRAME_METADATA_TYPE_LASER_POWER_LEVEL = 29,

    /**
     * @brief Laser status
     * @brief 0: Laser off, 1: Laser on
     */
    OB_FRAME_METADATA_TYPE_LASER_STATUS = 30,

    /**
     * @brief GPIO input data
     */
    OB_FRAME_METADATA_TYPE_GPIO_INPUT_DATA = 31,

    /**
     * @brief disparity search offset value
     */
    OB_FRAME_METADATA_TYPE_DISPARITY_SEARCH_OFFSET = 32,

    /**
     * @brief disparity search range
     */
    OB_FRAME_METADATA_TYPE_DISPARITY_SEARCH_RANGE = 33,

    /**
     * @brief The number of frame metadata types, using for types iterating
     * @attention It is not a valid frame metadata type
     */
    OB_FRAME_METADATA_TYPE_COUNT,
} ob_frame_metadata_type,
    OBFrameMetadataType;

/**
 * @brief For Linux, there are two ways to access the UVC device, libuvc and v4l2. The backend type is used to select the backend to access the device.
 *
 */
typedef enum {
    /**
     * @brief Auto detect system capabilities and device hint to select backend
     *
     */
    OB_UVC_BACKEND_TYPE_AUTO,

    /**
     * @brief Use libuvc backend to access the UVC device
     *
     */
    OB_UVC_BACKEND_TYPE_LIBUVC,

    /**
     * @brief Use v4l2 backend to access the UVC device
     *
     */
    OB_UVC_BACKEND_TYPE_V4L2,

    /**
     * @brief Use MSMF backend to access the UVC device
     */
    OB_UVC_BACKEND_TYPE_MSMF,
} ob_uvc_backend_type,
    OBUvcBackendType;

/**
 * @brief The playback status of the media
 */
typedef enum {
    OB_PLAYBACK_UNKNOWN,
    OB_PLAYBACK_PLAYING, /**< The media is playing */
    OB_PLAYBACK_PAUSED,  /**< The media is paused */
    OB_PLAYBACK_STOPPED, /**< The media is stopped */
    OB_PLAYBACK_COUNT,
} ob_playback_status,
    OBPlaybackStatus;

/**
 * @brief Action executed for the selected recording destination
 *
 * @details The action behavior is determined by @ref OB_PROP_RECORDING_DESTINATION_INT.
 */
typedef enum {
    OB_RECORDING_ACTION_STOP  = 0, /**< Stop SD-card recording, or play the "stop recording" voice prompt for host destination */
    OB_RECORDING_ACTION_START = 1, /**< Start SD-card recording, or play the "start recording" voice prompt for host destination */
} OBRecordingAction,
    ob_recording_action;

/**
 * @brief Device-side recording session status.
 */
typedef enum {
    OB_RECORDING_NOT_STARTED = 0, /**< The recording session exists but has not started. */
    OB_RECORDING             = 1, /**< Recording, stopping, or final file saving is in progress. */
    OB_RECORDING_STOPPED     = 2, /**< Recording completed normally. */
    OB_RECORDING_ABNORMAL    = 3, /**< Recording was interrupted or terminated abnormally. */
    OB_RECORDING_NOT_FOUND   = 4, /**< No recording session exists for the queried storage path. */
} OBRecordingSessionStatus,
    ob_recording_session_status;

/**
 * @brief Device-side result for one recording session.
 */
typedef struct {
    bool                     fileExists;        /**< Whether a recording file currently exists at the queried path. */
    uint64_t                 recordingDuration; /**< Recording duration, in seconds. */
    OBRecordingSessionStatus recordingStatus;   /**< Current or final recording session status. */
    uint8_t                  reserved;          /**< Reserved. */
} OBRecordingSessionResult,
    ob_recording_session_result;

/* Backward compatibility */
typedef OBRecordingAction OBRecordingPrompt;
typedef OBRecordingAction ob_recording_prompt;
#define OB_RECORDING_PROMPT_STOP OB_RECORDING_ACTION_STOP
#define OB_RECORDING_PROMPT_START OB_RECORDING_ACTION_START

/**
 * @brief Destination used for device recording
 */
typedef enum {
    OB_RECORDING_DESTINATION_SD_CARD = 0, /**< Record to the device SD card */
    OB_RECORDING_DESTINATION_HOST    = 1, /**< Record to the host computer */
} OBRecordingDestination,
    ob_recording_destination;

/**
 * @brief Language used by device voice prompts.
 */
typedef enum {
    OB_DEVICE_VOICE_PROMPT_LANGUAGE_CHINESE = 0, /**< Chinese voice prompts */
    OB_DEVICE_VOICE_PROMPT_LANGUAGE_ENGLISH = 1, /**< English voice prompts */
    OB_DEVICE_VOICE_PROMPT_LANGUAGE_VIETNAMESE = 2, /**< Vietnamese voice prompts */
} OBDeviceVoicePromptLanguage,
    ob_device_voice_prompt_language;

/**
 * @brief Wrist wear side stored on the device
 */
typedef enum {
    OB_WRIST_WEAR_SIDE_EGO   = 0, /**< Reported by Ego devices */
    OB_WRIST_WEAR_SIDE_LEFT  = 1, /**< Device is worn on the left wrist */
    OB_WRIST_WEAR_SIDE_RIGHT = 2, /**< Device is worn on the right wrist */
} OBWristWearSide,
    ob_wrist_wear_side;

/**
 * @brief Device installation side reported by the device
 */
typedef enum {
    OB_DEVICE_INSTALLATION_SIDE_UNKNOWN = 0, /**< The device does not report a generic left or right side */
    OB_DEVICE_INSTALLATION_SIDE_LEFT    = 1, /**< Device is installed on the left side */
    OB_DEVICE_INSTALLATION_SIDE_RIGHT   = 2, /**< Device is installed on the right side */
} OBDeviceInstallationSide,
    ob_device_installation_side;

/**
 * @brief Intra-camera Sync Reference based on the exposure start time, the exposure middle time, or the exposure end time.
 */
typedef enum {
    OB_START_OF_EXPOSURE = 0, /**< start of exposure */
    OB_MIDDLE_OF_EXPOSURE,    /**< middle of exposure */
    OB_END_OF_EXPOSURE,       /**< end of exposure  */
} ob_intra_camera_sync_reference,
    OBIntraCameraSyncReference;

// For compatibility
#define OB_FRAME_METADATA_TYPE_LASER_POWER_MODE OB_FRAME_METADATA_TYPE_LASER_POWER_LEVEL
#define OB_FRAME_METADATA_TYPE_EMITTER_MODE OB_FRAME_METADATA_TYPE_LASER_STATUS
#define START_OF_EXPOSURE OB_START_OF_EXPOSURE
#define MIDDLE_OF_EXPOSURE OB_MIDDLE_OF_EXPOSURE
#define END_OF_EXPOSURE OB_END_OF_EXPOSURE

/**
 * @brief Device access mode for GVCP device
 */
typedef enum {
    OB_DEVICE_ACCESS_DENIED    = 0,  ///< No access. This value is only used as a return value
    OB_DEVICE_EXCLUSIVE_ACCESS = 1,  ///< Exclusive access: full read/write, no other application allowed; can preempt existing monitor access
    OB_DEVICE_CONTROL_ACCESS   = 2,  ///< Control access: read/write allowed; other applications permitted read-only monitor access
    OB_DEVICE_MONITOR_ACCESS   = 3,  ///< Monitor access: read-only; no write or control privileges
    OB_DEVICE_DEFAULT_ACCESS   = 4,  ///< Default access: control access for capable devices, ignored otherwise
} ob_device_access_mode,
    OBDeviceAccessMode;

/**
 * @brief Device access state queried from GVCP CCP without opening the device.
 */
typedef enum {
    OB_DEVICE_ACCESS_STATE_UNKNOWN          = 0,  ///< The access state cannot be determined
    OB_DEVICE_ACCESS_STATE_UNSUPPORTED      = 1,  ///< The device or current build does not support access-state query
    OB_DEVICE_ACCESS_STATE_AVAILABLE        = 2,  ///< The device is available for control access
    OB_DEVICE_ACCESS_STATE_CONTROLLED       = 3,  ///< The device has a controller; monitor access may still be available
    OB_DEVICE_ACCESS_STATE_EXCLUSIVE        = 4,  ///< The device is held exclusively and cannot be accessed
    OB_DEVICE_ACCESS_STATE_UNREACHABLE      = 5,  ///< The device did not respond or the network path is unreachable
    OB_DEVICE_ACCESS_STATE_FW_NOT_SUPPORTED = 6,  ///< The device supports CCP, but the firmware version is too old
} ob_device_access_state,
    OBDeviceAccessState;

typedef enum {
    OB_IP_SOURCE_NONE       = 0,  ///< No IP configuration active (e.g. USB device).
    OB_IP_SOURCE_LLA        = 1,  ///< LLA (Link-Local Address / Auto IP).
    OB_IP_SOURCE_DHCP       = 2,  ///< DHCP (Dynamic Host Configuration Protocol).
    OB_IP_SOURCE_PERSISTENT = 3,  ///< Persistent IP (Static IP stored in memory).
} ob_ip_source_type,
    OBIpSourceType;

/**
 * @brief Host-side timestamp clock type for device.
 */
typedef enum {
    OB_CLOCK_TYPE_REALTIME  = 0, /**< Wall clock (system_clock), epoch-based. Default. */
    OB_CLOCK_TYPE_MONOTONIC = 1, /**< System monotonic clock, non-epoch. */
} OBClockType,
    ob_clock_type;

/**
 * @brief HID direction key type reported by the device.
 */
typedef enum {
    OB_DIRECTION_KEY_NONE    = 0,
    OB_DIRECTION_KEY_MIDDLE  = 1,
    OB_DIRECTION_KEY_LEFT    = 2,
    OB_DIRECTION_KEY_RIGHT   = 3,
    OB_DIRECTION_KEY_TOP     = 4,
    OB_DIRECTION_KEY_BOTTOM  = 5,
    OB_KEY_POWER             = 6,
    OB_KEY_VOLUME_UP         = 7,
    OB_KEY_VOLUME_DOWN       = 8,
    OB_KEY_WIFI_HANDLE_START = 20,
    OB_KEY_WIFI_HANDLE_RESET = 21,
} OBDirectionKey,
    ob_direction_key;

/**
 * @brief HID direction key press status.
 */
typedef enum {
    OB_DIRECTION_KEY_STATUS_NONE = 0,
    OB_DIRECTION_KEY_STATUS_SHORT_PRESS,
    OB_DIRECTION_KEY_STATUS_LONG_PRESS,
    OB_DIRECTION_KEY_STATUS_DOUBLE_PRESS,
} OBDirectionKeyStatus,
    ob_direction_key_status;

/**
 * @brief Direction key event information reported by the device.
 */
typedef struct {
    OBDirectionKey       key;
    OBDirectionKeyStatus status;
} OBDirectionKeyInfomation, ob_direction_key_infomation;

/**
 * @brief Battery information reported through HID.
 */
typedef struct {
    uint32_t capacity;      /**< Battery capacity reported by firmware. */
    uint32_t voltage;       /**< Battery voltage reported by firmware. */
    uint8_t  chargingState; /**< Charging state. 1: charging, 0: not charging. */
    int8_t   temperature;   /**< Battery temperature reported by firmware. */
    int8_t   hasBattery;    /**< Battery presence. 1: battery present, 0: no battery. */
} OBBatteryInfo, ob_battery_info;

/**
 * @brief Ego device work state reported through HID.
 */
typedef enum {
    OB_EGO_WORK_STATE_BOOTING          = 0,  /**< Device is booting. */
    OB_EGO_WORK_STATE_SELF_TESTING     = 1,  /**< Device self-test is running. */
    OB_EGO_WORK_STATE_READY            = 2,  /**< Device is ready. */
    OB_EGO_WORK_STATE_RECORD_COUNTDOWN = 3,  /**< Recording countdown is in progress. */
    OB_EGO_WORK_STATE_RECORDING        = 4,  /**< Device is recording. */
    OB_EGO_WORK_STATE_STOPPING_RECORD  = 5,  /**< Device is stopping recording. */
    OB_EGO_WORK_STATE_SAVING           = 6,  /**< File packaging or saving is in progress. */
    OB_EGO_WORK_STATE_FW_UPGRADING     = 7,  /**< Firmware upgrade is in progress. */
    OB_EGO_WORK_STATE_SHUTTING_DOWN    = 8,  /**< Device is shutting down. */
    OB_EGO_WORK_STATE_FAULT            = 9,  /**< Device is in a severe fault state. */
    OB_EGO_WORK_STATE_RECORD_SAVED     = 10, /**< Recording file has been saved successfully. */
} OBEgoWorkState,
    ob_ego_work_state;

/**
 * @brief Ego device state flags reported through HID. Multiple flags can be set at the same time.
 */
typedef enum {
    OB_EGO_STATE_NONE             = 0,       /**< No state flag is set. */
    OB_EGO_STATE_EXTERNAL_POWER   = 1U << 0, /**< External power is connected. */
    OB_EGO_STATE_AUDIO_MUTED      = 1U << 1, /**< Audio is muted. */
    OB_EGO_STATE_STORAGE_PRESENT  = 1U << 2, /**< Storage card is detected. */
    OB_EGO_STATE_WIFI_CONFIG_MODE = 1U << 3, /**< Device is in Wi-Fi configuration mode. */
    OB_EGO_STATE_WIFI_CONNECTED   = 1U << 4, /**< Wi-Fi is connected. */
    OB_EGO_STATE_BLE_CONNECTED    = 1U << 5, /**< BLE is connected. */
    OB_EGO_STATE_HOST_CONNECTED   = 1U << 6, /**< Host is connected. */
} OBEgoStateFlag,
    ob_ego_state_flag;

#define OB_BLUETOOTH_PAIRED_DEVICE_MAX_COUNT 11U
#define OB_BLUETOOTH_DEVICE_NAME_MAX_SIZE    32U
#define OB_WIFI_NAME_MAX_SIZE                 64U
#define OB_WIFI_PASSWORD_MAX_SIZE             64U

/**
 * @brief Wi-Fi configuration for Ego-series devices.
 *
 * Both fields are fixed-size, null-terminated UTF-8/ASCII buffers. Initialize
 * this structure to zero before setting either field so that unused bytes are
 * transmitted as zero padding.
 */
typedef struct {
    char wifi[OB_WIFI_NAME_MAX_SIZE];
    char password[OB_WIFI_PASSWORD_MAX_SIZE];
} OBWifiConfig,
    ob_wifi_config;

/**
 * @brief Future exposure time for OB_STRUCT_SCHEDULED_EXPOSURE_TIME.
 */
typedef struct {
    uint64_t exposureTimeUs; /**< Absolute UTC microseconds since 1970-01-01T00:00:00Z. */
} OBScheduledExposureTime, ob_scheduled_exposure_time;

/**
 * @brief Future I-frame request time for OB_STRUCT_SCHEDULED_I_FRAME_REQUEST_TIME.
 */
typedef struct {
    uint64_t requestTimeUs; /**< Absolute UTC microseconds since 1970-01-01T00:00:00Z. */
} OBScheduledIFrameRequestTime, ob_scheduled_i_frame_request_time;

/** @brief Device time synchronization source. */
typedef enum {
    OB_TIME_SYNC_MODE_BLE_PPS = 1, /**< Bluetooth Low Energy and PPS. */
    OB_TIME_SYNC_MODE_USB_PPS = 2, /**< USB and PPS. */
    OB_TIME_SYNC_MODE_TSF     = 3, /**< Timing Synchronization Function. */
} OBTimeSyncMode, ob_time_sync_mode;

/** @brief UTC-to-TSF offset returned by OB_STRUCT_UTC_TSF_ANCHOR. */
typedef struct {
    int64_t utcTsfOffset; /**< UTC-to-TSF offset in microseconds. */
    int64_t reserved;     /**< Reserved. */
} OBUtcTsfAnchor, ob_utc_tsf_anchor;

/**
 * @brief Bluetooth pairing state.
 */
typedef enum {
    OB_BLUETOOTH_PAIRING_STATE_UNPAIRED = 0, /**< No pairing records are stored. */
    OB_BLUETOOTH_PAIRING_STATE_VALID    = 1, /**< Stored pairing records are valid. */
    OB_BLUETOOTH_PAIRING_STATE_INVALID  = 2, /**< Stored pairing records are invalid. */
} OBBluetoothPairingState,
    ob_bluetooth_pairing_state;

/**
 * @brief A paired device Bluetooth name.
 *
 * @details The name is not null terminated. Only the first @ref name_length
 * bytes in @ref device_name are valid.
 */
typedef struct {
    uint16_t name_length;
    uint8_t  device_name[OB_BLUETOOTH_DEVICE_NAME_MAX_SIZE];
} OBBluetoothPairedDevice,
    ob_bluetooth_paired_device;

/**
 * @brief Parsed Bluetooth pairing information.
 *
 * @details paired_devices[0] is the main Ego device Bluetooth name. The
 * remaining entries are slave device names in the order returned by firmware.
 * When this API is used on a slave device, paired_devices[0] is the paired Ego
 * main device and paired_devices[1] is that slave device itself. This is an
 * SDK result structure, not the variable-length firmware payload.
 */
typedef struct {
    uint8_t                 pairing_state;
    uint8_t                 paired_device_count;
    uint16_t                reserved;
    uint32_t                pairing_time_s;
    OBBluetoothPairedDevice paired_devices[OB_BLUETOOTH_PAIRED_DEVICE_MAX_COUNT];
} OBBluetoothPairingInfo,
    ob_bluetooth_pairing_info;

/**
 * @brief Ego device error flags reported through HID. Multiple flags can be set at the same time.
 */
typedef enum {
    OB_EGO_ERROR_NONE                 = 0,          /**< No error flag is set. */
    OB_EGO_ERROR_UNKNOWN              = 1ULL << 0,  /**< Undefined error. */
    OB_EGO_ERROR_INTERNAL             = 1ULL << 1,  /**< Internal system error. */
    OB_EGO_ERROR_SELF_TEST            = 1ULL << 2,  /**< Power-on self-test failed. */
    OB_EGO_ERROR_CAMERA               = 1ULL << 3,  /**< Camera error. */
    OB_EGO_ERROR_IMU                  = 1ULL << 4,  /**< IMU error. */
    OB_EGO_ERROR_SYNC                 = 1ULL << 5,  /**< Synchronization error. */
    OB_EGO_ERROR_MIC                  = 1ULL << 6,  /**< Microphone error. */
    OB_EGO_ERROR_STORAGE_NOT_FOUND    = 1ULL << 7,  /**< Storage card is not detected. */
    OB_EGO_ERROR_STORAGE_READ_ONLY    = 1ULL << 8,  /**< Storage card is read-only. */
    OB_EGO_ERROR_STORAGE_LOW_SPACE    = 1ULL << 9,  /**< Storage space is low. */
    OB_EGO_ERROR_STORAGE_FULL         = 1ULL << 10, /**< Storage space is full. */
    OB_EGO_ERROR_STORAGE_WRITE        = 1ULL << 11, /**< Storage write error. */
    OB_EGO_ERROR_FILE_SAVE            = 1ULL << 12, /**< File packaging or saving failed. */
    OB_EGO_ERROR_POWER                = 1ULL << 13, /**< Power error. */
    OB_EGO_ERROR_OVER_TEMP_PROTECTION = 1ULL << 14, /**< Over-temperature protection is active. */
    OB_EGO_ERROR_WIFI_CONFIG          = 1ULL << 15, /**< Wi-Fi configuration failed. */
    OB_EGO_ERROR_WIFI_DISCONNECTED    = 1ULL << 16, /**< Wi-Fi disconnected unexpectedly. */
    OB_EGO_ERROR_BLE_DISCONNECTED     = 1ULL << 17, /**< BLE disconnected unexpectedly. */
    OB_EGO_ERROR_FW_UPGRADE           = 1ULL << 18, /**< Firmware upgrade failed. */
    OB_EGO_ERROR_RECORD_ABORTED       = 1ULL << 19, /**< Recording aborted unexpectedly. */
    OB_EGO_ERROR_VENC                 = 1ULL << 20, /**< Video encoder error. */
    OB_EGO_ERROR_POWER_LOW            = 1ULL << 21, /**< Battery level is low during recording (<=20% or 3.4V). */
    OB_EGO_ERROR_POWER_LOW_CRITICAL   = 1ULL << 22, /**< Battery level is critical during recording (<=15% or 3.3V). */
} OBEgoErrorFlag,
    ob_ego_error_flag;

/**
 * @brief Ego device state information reported through HID.
 */
typedef struct {
    uint32_t       protocol_version;   /**< Protocol version. */
    uint32_t       sequence;           /**< State packet sequence number. */
    OBEgoWorkState work_state;         /**< Current work state. */
    uint32_t       state_flags;        /**< Combined value of @ref OBEgoStateFlag. */
    uint64_t       error_flags;        /**< Combined value of @ref OBEgoErrorFlag. */
    uint64_t       storage_free_bytes; /**< Free storage space in bytes. */
    uint64_t recording_duration_ms;    /**< Duration of the most recent recording result in milliseconds. Valid only when recording_duration_valid is true. */
    bool     recording_duration_valid; /**< Whether recording_duration_ms is valid. */
    uint8_t  reserved[7];              /**< Reserved for future use. */
} OBEgoStateReport, ob_ego_state_report;

/**
 * @brief Completed firmware recording result.
 *
 * The directory and part-name pointers are valid only during the callback.
 */
typedef struct {
    OBEgoStateReport state;
    const char      *recording_directory;
    uint32_t         directory_size;
    const char (*part_names)[OB_FW_RECORDING_PART_NAME_SIZE];
    uint32_t part_count;
    bool     directory_valid;
    bool     part_list_valid;
} OBEgoRecordingResult, ob_ego_recording_result;

/**
 * @brief Callback for file transfer
 *
 * @param[in] state Transmission status
 * @param[in] message Transfer status information
 * @param[in] percent Transfer progress percentage
 * @param[in] user_data User-defined data
 */
typedef void (*ob_file_send_callback)(ob_file_tran_state state, const char *message, uint8_t percent, void *user_data);

/**
 * @brief Callback for firmware upgrade
 *
 * @param[in] state Upgrade status
 * @param[in] message Upgrade status information
 * @param[in] percent Upgrade progress percentage
 * @param[in] user_data User-defined data
 */
typedef void (*ob_device_fw_update_callback)(ob_fw_update_state state, const char *message, uint8_t percent, void *user_data);

/**
 * @brief Callback for device status
 *
 * @param[in] state Device status
 * @param[in] message Device status information
 * @param[in] user_data User-defined data
 */
typedef void (*ob_device_state_callback)(ob_device_state state, const char *message, void *user_data);

/**
 * @brief Callback for HID direction key event notifications.
 *
 * @param[in] info Direction key event information.
 * @param[in] user_data User-defined data.
 */
typedef void (*ob_device_direction_key_callback)(const OBDirectionKeyInfomation *info, void *user_data);

/**
 * @brief Callback for HID battery information notifications.
 *
 * @param[in] info Battery information.
 * @param[in] user_data User-defined data.
 */
typedef void (*ob_battery_info_callback)(const OBBatteryInfo *info, void *user_data);

/**
 * @brief Callback for Ego HID state notifications.
 *
 * @param[in] state Ego device state information.
 * @param[in] user_data User-defined data.
 */
typedef void (*ob_ego_state_callback)(const OBEgoStateReport *state, void *user_data);

/**
 * @brief Callback for a completed Ego firmware recording result.
 */
typedef void (*ob_ego_recording_result_callback)(const OBEgoRecordingResult *result, void *user_data);

/**
 * @brief Callback for writing data
 *
 * @param[in] state Write data status
 * @param[in] percent Write data percentage
 * @param[in] user_data User-defined data
 */
typedef void (*ob_set_data_callback)(ob_data_tran_state state, uint8_t percent, void *user_data);

/**
 * @brief Callback for reading data
 *
 * @param[in] state Read data status
 * @param[in] dataChunk Read the returned data block
 * @param[in] user_data User-defined data
 */
typedef void (*ob_get_data_callback)(ob_data_tran_state state, ob_data_chunk *dataChunk, void *user_data);

/**
 * @brief Callback for exporting firmware log files.
 *
 * @param[in] file_name Current log file name without path.
 * @param[in] state Current packet status.
 * @param[in] data Current packet payload. Can be NULL when data_size is 0.
 * @param[in] data_size Current packet payload size.
 * @param[in] total_file_count Total log file count in the export package.
 * @param[in] completed_file_count Completed log file count.
 * @param[in] user_data User-defined data.
 */
typedef void (*ob_fw_log_packet_callback)(const char *file_name, ob_fw_log_packet_state state, const uint8_t *data, uint32_t data_size,
                                          uint32_t total_file_count, uint32_t completed_file_count, void *user_data);

/**
 * @brief Callback for media status (recording and playback)
 *
 * @param[in] state Condition
 * @param[in] user_data User-defined data
 */
typedef void (*ob_media_state_callback)(ob_media_state state, void *user_data);

/**
 * @brief Callback for device change
 *
 * @param[in] removed List of deleted (dropped) devices
 * @param[in] added List of added (online) devices
 * @param[in] user_data User-defined data
 */
typedef void (*ob_device_changed_callback)(ob_device_list *removed, ob_device_list *added, void *user_data);

// typedef void (*ob_net_device_added_callback)(const char *added, void *user_data);
// typedef void (*ob_net_device_removed_callback)(const char *removed, void *user_data);

/**
 * @brief Callback for frame
 *
 * @param[in] frame Frame object
 * @param[in] user_data User-defined data
 */
typedef void (*ob_frame_callback)(ob_frame *frame, void *user_data);
#define ob_filter_callback ob_frame_callback
#define ob_playback_callback ob_frame_callback

/**
 * @brief Callback for frameset
 *
 * @param[in] frameset Frameset object
 * @param[in] user_data User-defined data
 */
typedef void (*ob_frameset_callback)(ob_frame *frameset, void *user_data);

/**
 * @brief Customize the delete callback
 *
 * @param[in] buffer Data that needs to be deleted
 * @param[in] user_data User-defined data
 */
typedef void(ob_frame_destroy_callback)(uint8_t *buffer, void *user_data);

/**
 * @brief Callback for receiving log
 *
 * @param[in] severity Current log level
 * @param[in] message Log message
 * @param[in] user_data User-defined data
 */
typedef void(ob_log_callback)(ob_log_severity severity, const char *message, void *user_data);

/**
 * @brief Callback for playback status notification
 *
 * @param[in] status Playback status
 * @param[in] user_data User-defined data
 */
typedef void (*ob_playback_status_changed_callback)(ob_playback_status status, void *user_data);

/**
 * @brief Callback for pipeline status notification
 *
 * @param[in] status Pipeline status
 * @param[in] user_data User-defined data
 */
typedef void (*ob_pipeline_status_callback)(ob_pipeline_status status, void *user_data);

/**
 * @brief Callback Id
 */
typedef uint64_t OBCallbackId, ob_callback_id;
#define INVALID_CALLBACK_ID (0)

/**
 * @brief Check if the sensor_type is a video sensor
 *
 * @param[in] sensor_type Sensor type to check
 * @return True if sensor_type is a video sensor, false otherwise
 */
#define ob_is_video_sensor_type(sensor_type)                                                                                                                   \
    (sensor_type == OB_SENSOR_COLOR || sensor_type == OB_SENSOR_COLOR_LEFT || sensor_type == OB_SENSOR_COLOR_RIGHT || sensor_type == OB_SENSOR_COLOR_SIDE_LEFT \
     || sensor_type == OB_SENSOR_COLOR_SIDE_RIGHT || sensor_type == OB_SENSOR_COLOR_TOP || sensor_type == OB_SENSOR_COLOR_LEFT_EYE                         \
     || sensor_type == OB_SENSOR_COLOR_RIGHT_EYE || sensor_type == OB_SENSOR_COLOR_LEFT_FRONT || sensor_type == OB_SENSOR_COLOR_RIGHT_FRONT                 \
     || sensor_type == OB_SENSOR_DEPTH || sensor_type == OB_SENSOR_IR                                                                                         \
     || sensor_type == OB_SENSOR_IR_LEFT || sensor_type == OB_SENSOR_IR_RIGHT || sensor_type == OB_SENSOR_CONFIDENCE)

/**
 * @brief check if the stream_type is a video stream
 *
 * @param[in] stream_type Stream type to check
 * @return True if stream_type is a video stream, false otherwise
 */
#define ob_is_video_stream_type(stream_type)                                                                                                                   \
    (stream_type == OB_STREAM_COLOR || stream_type == OB_STREAM_COLOR_LEFT || stream_type == OB_STREAM_COLOR_RIGHT || stream_type == OB_STREAM_COLOR_SIDE_LEFT \
     || stream_type == OB_STREAM_COLOR_SIDE_RIGHT || stream_type == OB_STREAM_COLOR_TOP || stream_type == OB_STREAM_COLOR_LEFT_EYE                         \
     || stream_type == OB_STREAM_COLOR_RIGHT_EYE || stream_type == OB_STREAM_COLOR_LEFT_FRONT || stream_type == OB_STREAM_COLOR_RIGHT_FRONT                 \
     || stream_type == OB_STREAM_DEPTH || stream_type == OB_STREAM_IR                                                                                         \
     || stream_type == OB_STREAM_IR_LEFT || stream_type == OB_STREAM_IR_RIGHT || stream_type == OB_STREAM_VIDEO || stream_type == OB_STREAM_CONFIDENCE)

/**
 * @brief Check if sensor_type is an IR sensor
 *
 * @param[in] sensor_type Sensor type to check
 * @return True if sensor_type is an IR sensor, false otherwise
 */
#define is_ir_sensor(sensor_type) (sensor_type == OB_SENSOR_IR || sensor_type == OB_SENSOR_IR_LEFT || sensor_type == OB_SENSOR_IR_RIGHT)
#define isIRSensor is_ir_sensor

/**
 * @brief Check if sensor_type is an Color sensor
 *
 * @param sensor_type Sensor type to check
 * @return True if sensor_type is an Color sensor, false otherwise
 */
#define is_color_sensor(sensor_type)                                                                                                                           \
    (sensor_type == OB_SENSOR_COLOR || sensor_type == OB_SENSOR_COLOR_LEFT || sensor_type == OB_SENSOR_COLOR_RIGHT || sensor_type == OB_SENSOR_COLOR_SIDE_LEFT \
     || sensor_type == OB_SENSOR_COLOR_SIDE_RIGHT || sensor_type == OB_SENSOR_COLOR_TOP || sensor_type == OB_SENSOR_COLOR_LEFT_EYE                         \
     || sensor_type == OB_SENSOR_COLOR_RIGHT_EYE || sensor_type == OB_SENSOR_COLOR_LEFT_FRONT || sensor_type == OB_SENSOR_COLOR_RIGHT_FRONT)
#define isColorSensor is_color_sensor

/**
 * @brief Check if stream_type is an IR stream
 *
 * @param[in] stream_type Stream type to check
 * @return True if stream_type is an IR stream, false otherwise
 */
#define is_ir_stream(stream_type) (stream_type == OB_STREAM_IR || stream_type == OB_STREAM_IR_LEFT || stream_type == OB_STREAM_IR_RIGHT)
#define isIRStream is_ir_stream

/**
 * @brief Check if stream_type is an Color stream
 *
 * @param stream_type Stream type to check
 * @return True if stream_type is an Color stream, false otherwise
 */
#define is_color_stream(stream_type)                                                                                                                           \
    (stream_type == OB_STREAM_COLOR || stream_type == OB_STREAM_COLOR_LEFT || stream_type == OB_STREAM_COLOR_RIGHT || stream_type == OB_STREAM_COLOR_SIDE_LEFT \
     || stream_type == OB_STREAM_COLOR_SIDE_RIGHT || stream_type == OB_STREAM_COLOR_TOP || stream_type == OB_STREAM_COLOR_LEFT_EYE                         \
     || stream_type == OB_STREAM_COLOR_RIGHT_EYE || stream_type == OB_STREAM_COLOR_LEFT_FRONT || stream_type == OB_STREAM_COLOR_RIGHT_FRONT)
#define isColorStream is_color_stream

/**
 * @brief Check if frame_type is an IR frame
 *
 * @param[in] frame_type Frame type to check
 * @return True if frame_type is an IR frame, false otherwise
 */
#define is_ir_frame(frame_type) (frame_type == OB_FRAME_IR || frame_type == OB_FRAME_IR_LEFT || frame_type == OB_FRAME_IR_RIGHT)
#define isIRFrame is_ir_frame

/**
 * @brief Check if frame_type is an Color frame
 *
 * @param frame_type Frame type to check
 * @return True if frame_type is an Color frame, false otherwise
 */
#define is_color_frame(frame_type)                                                                                                                     \
    (frame_type == OB_FRAME_COLOR || frame_type == OB_FRAME_COLOR_LEFT || frame_type == OB_FRAME_COLOR_RIGHT || frame_type == OB_FRAME_COLOR_SIDE_LEFT \
     || frame_type == OB_FRAME_COLOR_SIDE_RIGHT || frame_type == OB_FRAME_COLOR_TOP || frame_type == OB_FRAME_COLOR_LEFT_EYE                         \
     || frame_type == OB_FRAME_COLOR_RIGHT_EYE || frame_type == OB_FRAME_COLOR_LEFT_FRONT || frame_type == OB_FRAME_COLOR_RIGHT_FRONT)
#define isColorFrame is_color_frame

/**
 * @brief The default Decrypt Key
 */
#define OB_DEFAULT_DECRYPT_KEY (nullptr)

// ---- SD-card file service (EGO network device) --------------------------

/**
 * @brief State of an SD-card file download/transfer operation.
 */
typedef enum {
    OB_SDCARD_DOWNLOAD_TRANSFERRING          = 0, /**< Transfer in progress. */
    OB_SDCARD_DOWNLOAD_DONE                  = 1, /**< Transfer completed successfully. */
    OB_SDCARD_DOWNLOAD_FAILED                = 2, /**< Transfer failed (unclassified). */
    OB_SDCARD_DOWNLOAD_CANCELLED             = 3, /**< Transfer was cancelled by the caller. */
    OB_SDCARD_DOWNLOAD_FAILED_NOT_FOUND      = 4, /**< Path not found on the SD card (HTTP 404). */
    OB_SDCARD_DOWNLOAD_FAILED_TIMEOUT        = 5, /**< Network timeout or stalled transfer. */
    OB_SDCARD_DOWNLOAD_FAILED_NETWORK        = 6, /**< Network / connection error. */
    OB_SDCARD_DOWNLOAD_FAILED_SERVER         = 7, /**< Remote server rejected the upload (non-2xx). */
    OB_SDCARD_DOWNLOAD_FAILED_BUSY           = 8, /**< Device upload task slots full (HTTP 503); retry later. */
    OB_SDCARD_DOWNLOAD_FAILED_CAMERA_STREAMING = 9, /**< Camera is streaming; file service blocked (HTTP 409). Wait for streaming to stop. */
} OBSdcardDownloadState,
    ob_sdcard_download_state;

/**
 * @brief Destination type for ob_device_download_sdcard_file().
 */
typedef enum {
    OB_SDCARD_DOWNLOAD_TO_LOCAL = 0, /**< Download to a local file on the host machine. */
    OB_SDCARD_DOWNLOAD_TO_URL   = 1, /**< Device pushes to a remote HTTP URL. */
} OBSdcardDownloadDestination,
    ob_sdcard_download_destination;

/**
 * @brief Result of ob_device_get_sdcard_file_info().
 */
typedef struct {
    bool     exists;      /**< Whether the path exists on the SD card. */
    bool     isDir;       /**< Whether the path is a directory. */
    uint64_t size;        /**< File size in bytes; 0 for directories. */
    bool     hasDuration; /**< Whether durationMs is valid. */
    uint64_t durationMs;  /**< Recording duration in milliseconds when hasDuration is true. */
} OBDeviceSdcardFileInfo,
    ob_device_sdcard_file_info;

/**
 * @brief One entry returned by ob_device_get_sdcard_file_list().
 */
typedef struct {
    char     name[512]; /**< Entry name (not a full path unless recursive). Null-terminated UTF-8. */
    bool     isDir;     /**< Whether the entry is a directory. */
    uint64_t size;      /**< File size in bytes; 0 for directories. */
} OBDeviceSdcardFileEntry,
    ob_device_sdcard_file_entry;

/**
 * @brief Progress callback for ob_device_download_sdcard_file().
 *
 * @param[in] state     Current transfer state.
 * @param[in] file_name Name of the file or directory being transferred.
 * @param[in] percent   Transfer progress 0~100; -1 when unknown
 *                      (directory .tar stream or TO_URL — no incremental
 *                       progress is available from the device firmware).
 * @param[in] user_data Caller context passed to ob_device_download_sdcard_file().
 */
typedef void (*ob_device_sdcard_download_progress_callback)(ob_sdcard_download_state state, const char *file_name, int percent, const char *md5_base64, void *user_data);

/** @brief Firmware states included in an upload-task list. */
typedef enum {
    OB_SDCARD_UPLOAD_TASK_PENDING = 0,
    OB_SDCARD_UPLOAD_TASK_UPLOADING = 1,
    OB_SDCARD_UPLOAD_TASK_DONE = 2
} OBSdcardUploadTaskState, ob_sdcard_upload_task_state;

/** @brief One active or retained successful task. Strings are callback-scoped. */
typedef struct {
    const char *task_id;
    const char *file_path;
    ob_sdcard_upload_task_state state;
    int32_t percent;
    const char *md5_base64; /**< Base64 MD5 for DONE when provided; otherwise empty. */
} OBSdcardUploadTaskInfo, ob_sdcard_upload_task_info;

/**
 * @brief One list of active/retained successful tasks or a query error.
 * @details On success, task_count may be zero and tasks may be NULL. On failure,
 *          tasks is NULL and task_count is zero. Applications can retain a copy
 *          of the last success as stale information. All pointers are callback-scoped.
 */
typedef struct {
    bool query_success;
    const ob_sdcard_upload_task_info *tasks;
    uint32_t task_count;
    int32_t query_error_code;
    const char *query_error_message;
} OBSdcardUploadTaskListResult, ob_sdcard_upload_task_list_result;

typedef void (*ob_sdcard_upload_task_list_callback)(const ob_sdcard_upload_task_list_result *result, void *user_data);

// ---- end SD-card file service -------------------------------------------

#ifdef __cplusplus
}
#endif

#pragma pack(pop)
