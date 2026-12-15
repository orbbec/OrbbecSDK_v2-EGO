/*********************************************************************
 * Software License Agreement (BSD License)
 *
 *  Copyright (C) 2010-2012 Ken Tossell
 *  All rights reserved.
 *
 *  Redistribution and use in source and binary forms, with or without
 *  modification, are permitted provided that the following conditions
 *  are met:
 *
 *   * Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 *   * Redistributions in binary form must reproduce the above
 *     copyright notice, this list of conditions and the following
 *     disclaimer in the documentation and/or other materials provided
 *     with the distribution.
 *   * Neither the name of the author nor other contributors may be
 *     used to endorse or promote products derived from this software
 *     without specific prior written permission.
 *
 *  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 *  "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 *  LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
 *  FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
 *  COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
 *  INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
 *  BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 *  LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 *  CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 *  LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN
 *  ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 *  POSSIBILITY OF SUCH DAMAGE.
 *********************************************************************/
/**
 * @defgroup streaming Streaming control functions
 * @brief Tools for creating, managing and consuming video streams
 */

#include "libuvc/libuvc.h"
#include "libuvc/libuvc_internal.h"
#include "errno.h"
#include <stdarg.h>

#ifdef _MSC_VER

#define DELTA_EPOCH_IN_MICROSECS 116444736000000000Ui64

// gettimeofday - get time of day for Windows;
// A gettimeofday implementation for Microsoft Windows;
// Public domain code, author "ponnada";
int gettimeofday(struct timeval *tv, struct timezone *tz) {
    FILETIME         ft;
    unsigned __int64 tmpres = 0;
    static int       tzflag = 0;
    if(NULL != tv) {
        GetSystemTimeAsFileTime(&ft);
        tmpres |= ft.dwHighDateTime;
        tmpres <<= 32;
        tmpres |= ft.dwLowDateTime;
        tmpres /= 10;
        tmpres -= DELTA_EPOCH_IN_MICROSECS;
        tv->tv_sec  = (long)(tmpres / 1000000UL);
        tv->tv_usec = (long)(tmpres % 1000000UL);
    }
    return 0;
}
#endif  // _MSC_VER
uvc_frame_desc_t *uvc_find_frame_desc_stream(uvc_stream_handle_t *strmh, uint16_t format_id, uint16_t frame_id);
uvc_frame_desc_t *uvc_find_frame_desc(uvc_device_handle_t *devh, uint16_t format_id, uint16_t frame_id);
void             *_uvc_user_caller(void *arg);
uvc_error_t       _uvc_populate_frame(uvc_stream_handle_t *strmh, const uvc_frame_slot_t *slot);

static uvc_streaming_interface_t *_uvc_get_stream_if(uvc_device_handle_t *devh, int interface_idx);
static uvc_stream_handle_t       *_uvc_get_stream_by_interface(uvc_device_handle_t *devh, int interface_idx);

struct format_table_entry {
    enum uvc_frame_format  format;
    uint8_t                abstract_fmt;
    uint8_t                guid[16];
    int                    children_count;
    enum uvc_frame_format *children;
};

struct format_table_entry *_get_format_entry(enum uvc_frame_format format) {
#define ABS_FMT(_fmt, _num, ...)                                                                                                                     \
    case _fmt: {                                                                                                                                     \
        static enum uvc_frame_format     _fmt##_children[] = __VA_ARGS__;                                                                            \
        static struct format_table_entry _fmt##_entry      = { _fmt, 0, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, _num, _fmt##_children }; \
        return &_fmt##_entry;                                                                                                                        \
    }

#define FMT(_fmt, ...)                                                                     \
    case _fmt: {                                                                           \
        static struct format_table_entry _fmt##_entry = { _fmt, 0, __VA_ARGS__, 0, NULL }; \
        return &_fmt##_entry;                                                              \
    }

    switch(format) {
        /* Define new formats here */
        ABS_FMT(UVC_FRAME_FORMAT_ANY, 2, { UVC_FRAME_FORMAT_UNCOMPRESSED, UVC_FRAME_FORMAT_COMPRESSED })

        ABS_FMT(UVC_FRAME_FORMAT_UNCOMPRESSED, 15,
                { UVC_FRAME_FORMAT_YUYV, UVC_FRAME_FORMAT_UYVY, UVC_FRAME_FORMAT_GRAY8, UVC_FRAME_FORMAT_GRAY16, UVC_FRAME_FORMAT_NV12, UVC_FRAME_FORMAT_BGR,
                  UVC_FRAME_FORMAT_Y8, UVC_FRAME_FORMAT_Y10, UVC_FRAME_FORMAT_Y11, UVC_FRAME_FORMAT_Y12, UVC_FRAME_FORMAT_Y14, UVC_FRAME_FORMAT_Z16,
                  UVC_FRAME_FORMAT_YV12, UVC_FRAME_FORMAT_BY8, UVC_FRAME_FORMAT_BA81 })
        FMT(UVC_FRAME_FORMAT_YUYV, { 'Y', 'U', 'Y', '2', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_UYVY, { 'U', 'Y', 'V', 'Y', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_GRAY8, { 'Y', '8', '0', '0', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_GRAY16, { 'Y', '1', '6', ' ', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_Y8, { 'Y', '8', ' ', ' ', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_Y10, { 'Y', '1', '0', ' ', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_Y11, { 'Y', '1', '1', ' ', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_Y12, { 'Y', '1', '2', ' ', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_Y14, { 'Y', '1', '4', ' ', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_Z16, { 'Z', '1', '6', ' ', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_YV12, { 'Y', 'V', '1', '2', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_NV12, { 'N', 'V', '1', '2', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_BGR, { 0x7d, 0xeb, 0x36, 0xe4, 0x4f, 0x52, 0xce, 0x11, 0x9f, 0x53, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70 })
        FMT(UVC_FRAME_FORMAT_BY8, { 'B', 'Y', '8', ' ', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_BA81, { 'B', 'A', '8', '1', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_SGRBG8, { 'G', 'R', 'B', 'G', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_SGBRG8, { 'G', 'B', 'R', 'G', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_SRGGB8, { 'R', 'G', 'G', 'B', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_SBGGR8, { 'B', 'G', 'G', 'R', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        ABS_FMT(UVC_FRAME_FORMAT_COMPRESSED, 3, { UVC_FRAME_FORMAT_MJPEG, UVC_FRAME_FORMAT_H264, UVC_FRAME_FORMAT_RVL })
        FMT(UVC_FRAME_FORMAT_MJPEG, { 'M', 'J', 'P', 'G' })
        FMT(UVC_FRAME_FORMAT_H264, { 'H', '2', '6', '4', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_HEVC, { 'H', 'E', 'V', 'C', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_I420, { 'I', '4', '2', '0', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
        FMT(UVC_FRAME_FORMAT_RVL, { 'R', 'V', 'L', ' ', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 })
    default:
        return NULL;
    }

#undef ABS_FMT
#undef FMT
}

static uint8_t _uvc_frame_format_matches_guid(enum uvc_frame_format fmt, uint8_t guid[16]) {
    struct format_table_entry *format;
    int                        child_idx;

    format = _get_format_entry(fmt);
    if(!format)
        return 0;

    if(!format->abstract_fmt && !memcmp(guid, format->guid, 16))
        return 1;

    for(child_idx = 0; child_idx < format->children_count; child_idx++) {
        if(_uvc_frame_format_matches_guid(format->children[child_idx], guid))
            return 1;
    }

    return 0;
}

static enum uvc_frame_format uvc_frame_format_for_guid(uint8_t guid[16]) {
    struct format_table_entry *format;
    enum uvc_frame_format      fmt;

    for(fmt = 0; fmt < UVC_FRAME_FORMAT_COUNT; ++fmt) {
        format = _get_format_entry(fmt);
        if(!format || format->abstract_fmt)
            continue;
        if(!memcmp(format->guid, guid, 16))
            return format->format;
    }

    return UVC_FRAME_FORMAT_UNKNOWN;
}

/** @internal
 * Run a streaming control query
 * @param[in] devh UVC device
 * @param[in,out] ctrl Control block
 * @param[in] probe Whether this is a probe query or a commit query
 * @param[in] req Query type
 */
uvc_error_t uvc_query_stream_ctrl(uvc_device_handle_t *devh, uvc_stream_ctrl_t *ctrl, uint8_t probe, enum uvc_req_code req) {
    uint8_t     buf[34];
    size_t      len;
    uvc_error_t err;

    memset(buf, 0, sizeof(buf));

    if(devh->info->ctrl_if.bcdUVC >= 0x0110)
        len = 34;
    else
        len = 26;

    /* prepare for a SET transfer */
    if(req == UVC_SET_CUR) {
        SHORT_TO_SW(ctrl->bmHint, buf);
        buf[2] = ctrl->bFormatIndex;
        buf[3] = ctrl->bFrameIndex;
        INT_TO_DW(ctrl->dwFrameInterval, buf + 4);
        SHORT_TO_SW(ctrl->wKeyFrameRate, buf + 8);
        SHORT_TO_SW(ctrl->wPFrameRate, buf + 10);
        SHORT_TO_SW(ctrl->wCompQuality, buf + 12);
        SHORT_TO_SW(ctrl->wCompWindowSize, buf + 14);
        SHORT_TO_SW(ctrl->wDelay, buf + 16);
        INT_TO_DW(ctrl->dwMaxVideoFrameSize, buf + 18);
        INT_TO_DW(ctrl->dwMaxPayloadTransferSize, buf + 22);

        if(len == 34) {
            INT_TO_DW(ctrl->dwClockFrequency, buf + 26);
            buf[30] = ctrl->bmFramingInfo;
            buf[31] = ctrl->bPreferredVersion;
            buf[32] = ctrl->bMinVersion;
            buf[33] = ctrl->bMaxVersion;
            /** @todo support UVC 1.1 */
        }
    }

    /* do the transfer */
    err = libusb_control_transfer(devh->usb_devh, req == UVC_SET_CUR ? 0x21 : 0xA1, req, probe ? (UVC_VS_PROBE_CONTROL << 8) : (UVC_VS_COMMIT_CONTROL << 8),
                                  ctrl->bInterfaceNumber, buf, len, 0);

    if(err <= 0) {
        return err;
    }

    /* now decode following a GET transfer */
    if(req != UVC_SET_CUR) {
        ctrl->bmHint                   = SW_TO_SHORT(buf);
        ctrl->bFormatIndex             = buf[2];
        ctrl->bFrameIndex              = buf[3];
        ctrl->dwFrameInterval          = DW_TO_INT(buf + 4);
        ctrl->wKeyFrameRate            = SW_TO_SHORT(buf + 8);
        ctrl->wPFrameRate              = SW_TO_SHORT(buf + 10);
        ctrl->wCompQuality             = SW_TO_SHORT(buf + 12);
        ctrl->wCompWindowSize          = SW_TO_SHORT(buf + 14);
        ctrl->wDelay                   = SW_TO_SHORT(buf + 16);
        ctrl->dwMaxVideoFrameSize      = DW_TO_INT(buf + 18);
        ctrl->dwMaxPayloadTransferSize = DW_TO_INT(buf + 22);

        if(len == 34) {
            ctrl->dwClockFrequency  = DW_TO_INT(buf + 26);
            ctrl->bmFramingInfo     = buf[30];
            ctrl->bPreferredVersion = buf[31];
            ctrl->bMinVersion       = buf[32];
            ctrl->bMaxVersion       = buf[33];
            /** @todo support UVC 1.1 */
        }
        else
            ctrl->dwClockFrequency = devh->info->ctrl_if.dwClockFrequency;

        /* fix up block for cameras that fail to set dwMax* */
        if(ctrl->dwMaxVideoFrameSize == 0) {
            uvc_frame_desc_t *frame = uvc_find_frame_desc(devh, ctrl->bFormatIndex, ctrl->bFrameIndex);

            if(frame) {
                ctrl->dwMaxVideoFrameSize = frame->dwMaxVideoFrameBufferSize;
            }
        }
    }

    return UVC_SUCCESS;
}

/** @internal
 * Run a streaming control query
 * @param[in] devh UVC device
 * @param[in,out] ctrl Control block
 * @param[in] probe Whether this is a probe query or a commit query
 * @param[in] req Query type
 */
uvc_error_t uvc_query_still_ctrl(uvc_device_handle_t *devh, uvc_still_ctrl_t *still_ctrl, uint8_t probe, enum uvc_req_code req) {

    uint8_t      buf[11];
    const size_t len = 11;
    uvc_error_t  err;

    memset(buf, 0, sizeof(buf));

    if(req == UVC_SET_CUR) {
        /* prepare for a SET transfer */
        buf[0] = still_ctrl->bFormatIndex;
        buf[1] = still_ctrl->bFrameIndex;
        buf[2] = still_ctrl->bCompressionIndex;
        INT_TO_DW(still_ctrl->dwMaxVideoFrameSize, buf + 3);
        INT_TO_DW(still_ctrl->dwMaxPayloadTransferSize, buf + 7);
    }

    /* do the transfer */
    err = libusb_control_transfer(devh->usb_devh, req == UVC_SET_CUR ? 0x21 : 0xA1, req,
                                  probe ? (UVC_VS_STILL_PROBE_CONTROL << 8) : (UVC_VS_STILL_COMMIT_CONTROL << 8), still_ctrl->bInterfaceNumber, buf, len, 0);

    if(err <= 0) {
        return err;
    }

    /* now decode following a GET transfer */
    if(req != UVC_SET_CUR) {
        still_ctrl->bFormatIndex             = buf[0];
        still_ctrl->bFrameIndex              = buf[1];
        still_ctrl->bCompressionIndex        = buf[2];
        still_ctrl->dwMaxVideoFrameSize      = DW_TO_INT(buf + 3);
        still_ctrl->dwMaxPayloadTransferSize = DW_TO_INT(buf + 7);
    }

    return UVC_SUCCESS;
}

/** Initiate a method 2 (in stream) still capture
 * @ingroup streaming
 *
 * @param[in] devh Device handle
 * @param[in] still_ctrl Still capture control block
 */
uvc_error_t uvc_trigger_still(uvc_device_handle_t *devh, uvc_still_ctrl_t *still_ctrl) {
    uvc_stream_handle_t       *stream;
    uvc_streaming_interface_t *stream_if;
    uint8_t                    buf;
    uvc_error_t                err;

    /* Stream must be running for method 2 to work */
    stream = _uvc_get_stream_by_interface(devh, still_ctrl->bInterfaceNumber);
    if(!stream || !stream->running)
        return UVC_ERROR_NOT_SUPPORTED;

    /* Only method 2 is supported */
    stream_if = _uvc_get_stream_if(devh, still_ctrl->bInterfaceNumber);
    if(!stream_if || stream_if->bStillCaptureMethod != 2)
        return UVC_ERROR_NOT_SUPPORTED;

    /* prepare for a SET transfer */
    buf = 1;

    /* do the transfer */
    err = libusb_control_transfer(devh->usb_devh,
                                  0x21,  // type set
                                  UVC_SET_CUR, (UVC_VS_STILL_IMAGE_TRIGGER_CONTROL << 8), still_ctrl->bInterfaceNumber, &buf, 1, 0);

    if(err <= 0) {
        return err;
    }

    return UVC_SUCCESS;
}

/** @brief Reconfigure stream with a new stream format.
 * @ingroup streaming
 *
 * This may be executed whether or not the stream is running.
 *
 * @param[in] strmh Stream handle
 * @param[in] ctrl Control block, processed using {uvc_probe_stream_ctrl} or
 *             {uvc_get_stream_ctrl_format_size}
 */
uvc_error_t uvc_stream_ctrl(uvc_stream_handle_t *strmh, uvc_stream_ctrl_t *ctrl) {
    uvc_error_t ret;

    if(strmh->stream_if->bInterfaceNumber != ctrl->bInterfaceNumber)
        return UVC_ERROR_INVALID_PARAM;

    /* @todo Allow the stream to be modified without restarting the stream */
    if(strmh->running)
        return UVC_ERROR_BUSY;

    ret = uvc_query_stream_ctrl(strmh->devh, ctrl, 0, UVC_SET_CUR);
    if(ret != UVC_SUCCESS)
        return ret;

    strmh->cur_ctrl = *ctrl;
    return UVC_SUCCESS;
}

/** @internal
 * @brief Find the descriptor for a specific frame configuration
 * @param stream_if Stream interface
 * @param format_id Index of format class descriptor
 * @param frame_id Index of frame descriptor
 */
static uvc_frame_desc_t *_uvc_find_frame_desc_stream_if(uvc_streaming_interface_t *stream_if, uint16_t format_id, uint16_t frame_id) {

    uvc_format_desc_t *format = NULL;
    uvc_frame_desc_t  *frame  = NULL;

    DL_FOREACH(stream_if->format_descs, format) {
        if(format->bFormatIndex == format_id) {
            DL_FOREACH(format->frame_descs, frame) {
                if(frame->bFrameIndex == frame_id)
                    return frame;
            }
        }
    }

    return NULL;
}

uvc_frame_desc_t *uvc_find_frame_desc_stream(uvc_stream_handle_t *strmh, uint16_t format_id, uint16_t frame_id) {
    return _uvc_find_frame_desc_stream_if(strmh->stream_if, format_id, frame_id);
}

/** @internal
 * @brief Find the descriptor for a specific frame configuration
 * @param devh UVC device
 * @param format_id Index of format class descriptor
 * @param frame_id Index of frame descriptor
 */
uvc_frame_desc_t *uvc_find_frame_desc(uvc_device_handle_t *devh, uint16_t format_id, uint16_t frame_id) {

    uvc_streaming_interface_t *stream_if;
    uvc_frame_desc_t          *frame;

    DL_FOREACH(devh->info->stream_ifs, stream_if) {
        frame = _uvc_find_frame_desc_stream_if(stream_if, format_id, frame_id);
        if(frame)
            return frame;
    }

    return NULL;
}

/** Get a negotiated streaming control block for some common parameters.
 * @ingroup streaming
 *
 * @param[in] devh Device handle
 * @param[in,out] ctrl Control block
 * @param[in] format_class Type of streaming format
 * @param[in] width Desired frame width
 * @param[in] height Desired frame height
 * @param[in] fps Frame rate, frames per second
 */
uvc_error_t uvc_get_stream_ctrl_format_size(uvc_device_handle_t *devh, uvc_stream_ctrl_t *ctrl, enum uvc_frame_format cf, int width, int height, int fps) {
    uvc_streaming_interface_t *stream_if;

    /* find a matching frame descriptor and interval */
    DL_FOREACH(devh->info->stream_ifs, stream_if) {
        uvc_format_desc_t *format;

        DL_FOREACH(stream_if->format_descs, format) {
            uvc_frame_desc_t *frame;

            if(!_uvc_frame_format_matches_guid(cf, format->guidFormat))
                continue;

            DL_FOREACH(format->frame_descs, frame) {
                if(frame->wWidth != width || frame->wHeight != height)
                    continue;

                uint32_t *interval;

                ctrl->bInterfaceNumber = stream_if->bInterfaceNumber;
                UVC_DEBUG("claiming streaming interface %d", stream_if->bInterfaceNumber);
                uvc_claim_if(devh, ctrl->bInterfaceNumber);
                /* get the max values */
                uvc_query_stream_ctrl(devh, ctrl, 1, UVC_GET_MAX);

                if(frame->intervals) {
                    for(interval = frame->intervals; *interval; ++interval) {
                        // allow a fps rate of zero to mean "accept first rate available"
                        if(10000000 / *interval == (unsigned int)fps || fps == 0) {

                            ctrl->bmHint          = (1 << 0); /* don't negotiate interval */
                            ctrl->bFormatIndex    = format->bFormatIndex;
                            ctrl->bFrameIndex     = frame->bFrameIndex;
                            ctrl->dwFrameInterval = *interval;

                            goto found;
                        }
                    }
                }
                else {
                    uint32_t interval_100ns  = 10000000 / fps;
                    uint32_t interval_offset = interval_100ns - frame->dwMinFrameInterval;

                    if(interval_100ns >= frame->dwMinFrameInterval && interval_100ns <= frame->dwMaxFrameInterval
                       && !(interval_offset && (interval_offset % frame->dwFrameIntervalStep))) {

                        ctrl->bmHint          = (1 << 0);
                        ctrl->bFormatIndex    = format->bFormatIndex;
                        ctrl->bFrameIndex     = frame->bFrameIndex;
                        ctrl->dwFrameInterval = interval_100ns;

                        goto found;
                    }
                }
            }
        }
    }

    return UVC_ERROR_INVALID_MODE;

found:
    return uvc_probe_stream_ctrl(devh, ctrl);
}

/** Get a negotiated still control block for some common parameters.
 * @ingroup streaming
 *
 * @param[in] devh Device handle
 * @param[in] ctrl Control block
 * @param[in, out] still_ctrl Still capture control block
 * @param[in] width Desired frame width
 * @param[in] height Desired frame height
 */
uvc_error_t uvc_get_still_ctrl_format_size(uvc_device_handle_t *devh, uvc_stream_ctrl_t *ctrl, uvc_still_ctrl_t *still_ctrl, int width, int height) {
    uvc_streaming_interface_t *stream_if;
    uvc_still_frame_desc_t    *still;
    uvc_format_desc_t         *format;
    uvc_still_frame_res_t     *sizePattern;

    stream_if = _uvc_get_stream_if(devh, ctrl->bInterfaceNumber);

    /* Only method 2 is supported */
    if(!stream_if || stream_if->bStillCaptureMethod != 2)
        return UVC_ERROR_NOT_SUPPORTED;

    DL_FOREACH(stream_if->format_descs, format) {

        if(ctrl->bFormatIndex != format->bFormatIndex)
            continue;

        /* get the max values */
        uvc_query_still_ctrl(devh, still_ctrl, 1, UVC_GET_MAX);

        // look for still format
        DL_FOREACH(format->still_frame_desc, still) {
            DL_FOREACH(still->imageSizePatterns, sizePattern) {

                if(sizePattern->wWidth != width || sizePattern->wHeight != height)
                    continue;

                still_ctrl->bInterfaceNumber  = ctrl->bInterfaceNumber;
                still_ctrl->bFormatIndex      = format->bFormatIndex;
                still_ctrl->bFrameIndex       = sizePattern->bResolutionIndex;
                still_ctrl->bCompressionIndex = 0;  // TODO support compression index
                goto found;
            }
        }
    }

    return UVC_ERROR_INVALID_MODE;

found:
    return uvc_probe_still_ctrl(devh, still_ctrl);
}

/** @internal
 * Negotiate streaming parameters with the device
 *
 * @param[in] devh UVC device
 * @param[in,out] ctrl Control block
 */
uvc_error_t uvc_probe_stream_ctrl(uvc_device_handle_t *devh, uvc_stream_ctrl_t *ctrl) {

    uvc_query_stream_ctrl(devh, ctrl, 1, UVC_SET_CUR);

    uvc_query_stream_ctrl(devh, ctrl, 1, UVC_GET_CUR);

    /** @todo make sure that worked */
    return UVC_SUCCESS;
}

/** @internal
 * Negotiate still parameters with the device
 *
 * @param[in] devh UVC device
 * @param[in,out] still_ctrl Still capture control block
 */
uvc_error_t uvc_probe_still_ctrl(uvc_device_handle_t *devh, uvc_still_ctrl_t *still_ctrl) {

    int res = uvc_query_still_ctrl(devh, still_ctrl, 1, UVC_SET_CUR);

    if(res == UVC_SUCCESS) {
        res = uvc_query_still_ctrl(devh, still_ctrl, 1, UVC_GET_CUR);

        if(res == UVC_SUCCESS) {
            res = uvc_query_still_ctrl(devh, still_ctrl, 0, UVC_SET_CUR);
        }
    }

    return res;
}

static uvc_error_t _uvc_resolve_frame_capacity(uvc_stream_handle_t *strmh, size_t *capacity) {
    uvc_frame_desc_t *frame_desc;
    size_t            resolved;

    if(!strmh || !capacity)
        return UVC_ERROR_INVALID_PARAM;

    frame_desc = uvc_find_frame_desc(strmh->devh, strmh->cur_ctrl.bFormatIndex, strmh->cur_ctrl.bFrameIndex);
    if(!frame_desc)
        return UVC_ERROR_INVALID_MODE;

    resolved = strmh->cur_ctrl.dwMaxVideoFrameSize;
    if(frame_desc->dwMaxVideoFrameBufferSize > resolved)
        resolved = frame_desc->dwMaxVideoFrameBufferSize;
    if(resolved == 0 || resolved > LIBUVC_MAX_FRAME_BUF_SIZE)
        return UVC_ERROR_INVALID_MODE;

    *capacity = resolved;
    return UVC_SUCCESS;
}

static int _uvc_resolve_slot_count(size_t frame_capacity) {
    size_t slots = LIBUVC_FRAME_POOL_MAX_BYTES / frame_capacity;

    if(slots > LIBUVC_FRAME_POOL_MAX_SLOTS)
        slots = LIBUVC_FRAME_POOL_MAX_SLOTS;
    return slots >= LIBUVC_FRAME_POOL_MIN_SLOTS ? (int)slots : 0;
}

static void _uvc_reset_assembly(uvc_stream_handle_t *strmh) {
    strmh->got_bytes                = 0;
    strmh->meta_got_bytes           = 0;
    strmh->payload_header_got_bytes = 0;
    strmh->last_scr                 = 0;
    strmh->pts                      = 0;
    if(strmh->ego_trace_enabled) {
        memset(&strmh->ego_header_trace, 0, sizeof(strmh->ego_header_trace));
    }
}

static void _uvc_set_assembly_slot(uvc_stream_handle_t *strmh, int slot_idx) {
    uvc_frame_slot_t *slot = &strmh->fq_slots[slot_idx];

    strmh->fq_outbuf_slot         = slot_idx;
    strmh->outbuf                 = slot->buf;
    strmh->meta_outbuf            = slot->meta_buf;
    strmh->payload_header_outbuf  = slot->payload_header_buf;
    _uvc_reset_assembly(strmh);
}

/** @internal
 * @brief Publish the completed assembly slot and select a free slot for the
 * next frame.  When the consumer falls behind, discard the oldest ready frame
 * so streaming remains real-time and bounded.
 */
static void _uvc_swap_buffers(uvc_stream_handle_t *strmh, uint8_t header_info, uint8_t published_by_fid) {
    pthread_mutex_lock(&strmh->cb_mutex);

    uvc_frame_slot_t *completed = &strmh->fq_slots[strmh->fq_outbuf_slot];
    (void)clock_gettime(CLOCK_MONOTONIC, &completed->capture_time_finished);
    completed->bytes                = strmh->got_bytes;
    completed->meta_bytes           = strmh->meta_got_bytes;
    completed->payload_header_bytes = strmh->payload_header_got_bytes;
    completed->seq                  = strmh->seq;
    completed->pts                  = strmh->pts;
    completed->last_scr             = strmh->last_scr;
    if(strmh->ego_trace_enabled) {
        completed->ego_header_trace                  = strmh->ego_header_trace;
        completed->ego_header_trace.publish_transfer = strmh->ego_transfer;
        completed->ego_header_trace.publish_flags    = header_info;
        completed->ego_header_trace.published_by_fid = published_by_fid;
    }

    if(strmh->fq_free_count == 0 && strmh->fq_ready_count > 0) {
        int evicted = strmh->fq_ready[strmh->fq_ready_head];
        strmh->fq_ready_head = (strmh->fq_ready_head + 1) % strmh->fq_slot_count;
        strmh->fq_ready_count--;
        strmh->fq_free[strmh->fq_free_count++] = evicted;
        strmh->fq_dropped++;
        strmh->fq_dropped_queue_full++;
    }

    if(strmh->fq_free_count > 0) {
        int next_slot;
        strmh->fq_ready[strmh->fq_ready_tail] = strmh->fq_outbuf_slot;
        strmh->fq_ready_tail = (strmh->fq_ready_tail + 1) % strmh->fq_slot_count;
        strmh->fq_ready_count++;
        if((uint32_t)strmh->fq_ready_count > strmh->fq_ready_high_watermark)
            strmh->fq_ready_high_watermark = (uint32_t)strmh->fq_ready_count;
        next_slot = strmh->fq_free[--strmh->fq_free_count];
        _uvc_set_assembly_slot(strmh, next_slot);
    }
    else {
        /* This can only occur while the callback owns every other slot. */
        strmh->fq_dropped++;
        _uvc_reset_assembly(strmh);
    }

    pthread_cond_broadcast(&strmh->cb_cond);
    pthread_mutex_unlock(&strmh->cb_mutex);

    strmh->seq++;
}

/** @internal
 * @brief Process a payload transfer
 *
 * Processes stream, places frames into buffer, signals listeners
 * (such as user callback thread and any polling thread) on new frame
 *
 * @param payload Contents of the payload transfer, either a packet (isochronous) or a full
 * transfer (bulk mode)
 * @param payload_len Length of the payload transfer
 */
static void _uvc_ego_snapshot_header(uvc_stream_handle_t *strmh, uvc_ego_header_packet_t *packet, const uint8_t *payload, size_t payload_len) {
    const size_t prefix_size = payload_len < sizeof(packet->prefix) ? payload_len : sizeof(packet->prefix);
    packet->transfer     = strmh->ego_transfer;
    packet->requested    = strmh->ego_requested;
    packet->actual       = (uint32_t)payload_len;
    packet->assembly_seq = strmh->seq;
    packet->previous_fid = strmh->fid;
    packet->prefix_size  = (uint8_t)prefix_size;
    memcpy(packet->prefix, payload, prefix_size);
}

/* libuvc must not write Android logcat directly. Route EGO diagnostics through
 * the existing callback so the platform adapter owns the final log sink. */
static void _uvc_ego_report(uvc_stream_handle_t *strmh, const char *format, ...) {
    if(!strmh->diagnostic_cb)
        return;

    char message[512];
    int  prefix_len = snprintf(message, sizeof(message), "[EGO_UVC] ");
    if(prefix_len < 0 || (size_t)prefix_len >= sizeof(message))
        return;

    va_list args;
    va_start(args, format);
    vsnprintf(message + prefix_len, sizeof(message) - (size_t)prefix_len, format, args);
    va_end(args);
    /* A malformed payload is recoverable by dropping the current assembly and
     * waiting for the next FID; report it as an important SDK warning. Using
     * IMPORTANT keeps this evidence enabled even when detailed transfer
     * diagnostics are disabled. */
    strmh->diagnostic_cb(UVC_DIAG_IMPORTANT, message, strmh->diagnostic_user);
}

static void _uvc_ego_drop_invalid_header(uvc_stream_handle_t *strmh, const uint8_t *payload, size_t payload_len,
                                         size_t header_len, uint8_t header_info, uint32_t *counter, const char *type) {
    strmh->dropping_frame = 1;
    _uvc_reset_assembly(strmh);
    ++(*counter);
    _uvc_ego_snapshot_header(strmh, &strmh->ego_header_trace.rejected, payload, payload_len);
    if(*counter <= 8) {
        _uvc_ego_report(strmh, "type=%s id=%llu transfer=%u payload_len=%zu header_len=%zu flags=0x%02x action=drop_frame prefix=%02x%02x%02x%02x",
                        type, (unsigned long long)strmh->ego_trace_id, strmh->ego_transfer, payload_len, header_len, header_info,
                        payload_len >= 1 ? payload[0] : 0, payload_len >= 2 ? payload[1] : 0,
                        payload_len >= 3 ? payload[2] : 0, payload_len >= 4 ? payload[3] : 0);
    }
}

void _uvc_process_payload(uvc_stream_handle_t *strmh, uint8_t *payload, size_t payload_len) {
    size_t  header_len;
    uint8_t header_info;
    size_t  data_len;

    /* magic numbers for identifying header packets from some iSight cameras */
    static uint8_t isight_tag[] = { 0x11, 0x22, 0x33, 0x44, 0xde, 0xad, 0xbe, 0xef, 0xde, 0xad, 0xfa, 0xce };

    /* ignore empty payload transfers */
    if(payload_len == 0)
        return;

    /* Certain iSight cameras have strange behavior: They send header
     * information in a packet with no image data, and then the following
     * packets have only image data, with no more headers until the next frame.
     *
     * The iSight header: len(1), flags(1 or 2), 0x11223344(4),
     * 0xdeadbeefdeadface(8), ??(16)
     */

    if(strmh->devh->is_isight && (payload_len < 14 || memcmp(isight_tag, payload + 2, sizeof(isight_tag)))
       && (payload_len < 15 || memcmp(isight_tag, payload + 3, sizeof(isight_tag)))) {
        /* The payload transfer doesn't have any iSight magic, so it's all image data */
        header_len = 0;
        data_len   = payload_len;
    }
    else {
        header_len = payload[0];

        if(header_len > payload_len || (strmh->ego_trace_enabled && payload_len < 2)) {
            if(strmh->ego_trace_enabled)
                _uvc_ego_drop_invalid_header(strmh, payload, payload_len, header_len, payload_len >= 2 ? payload[1] : 0,
                                              &strmh->ego_bad_length, "invalid_header_len");
            else {
                strmh->dropping_frame = 1;
                _uvc_reset_assembly(strmh);
            }
            UVC_DEBUG("bogus packet: actual_len=%zd, header_len=%zd\n", payload_len, header_len);
            return;
        }

        if(strmh->ego_trace_enabled) {
            const uint8_t flags = payload[1];
            size_t min_header_len = 2;
            if(flags & UVC_STREAM_PTS)
                min_header_len += 4;
            if(flags & UVC_STREAM_SCR)
                min_header_len += 6;
            const int length_mismatch = header_len < min_header_len;
            if(length_mismatch) {
                _uvc_ego_drop_invalid_header(strmh, payload, payload_len, header_len, flags,
                                              &strmh->ego_invalid_layout, "invalid_header_layout");
                return;
            }
        }

        if(strmh->devh->is_isight)
            data_len = 0;
        else
            data_len = payload_len - header_len;
    }

    if(strmh->payload_header_got_bytes == 0 && header_len <= LIBUVC_XFER_PAYLOAD_HEADER_BUF_SIZE) {
        strmh->payload_header_got_bytes = header_len;
        memcpy(strmh->payload_header_outbuf, payload, header_len);
        if(strmh->ego_trace_enabled && header_len != 0) {
            _uvc_ego_snapshot_header(strmh, &strmh->ego_header_trace.cached, payload, payload_len);
        }
    }

    if(header_len < 2) {
        if(strmh->ego_trace_enabled) {
            ++strmh->ego_bad_length;
            _uvc_ego_snapshot_header(strmh, &strmh->ego_header_trace.rejected, payload, payload_len);
        }
        header_info = 0;
    }
    else {
        size_t variable_offset = 2;

        header_info = payload[1];

        const unsigned int eoh_missing = !(header_info & UVC_STREAM_EOH);
        const unsigned int stream_error = (header_info & 0x40) != 0;
        if(strmh->ego_trace_enabled) {
            if(eoh_missing)
                ++strmh->ego_eoh_missing;
            if(stream_error) {
                ++strmh->ego_error_headers;
            }

            /* Both conditions commonly describe the same transfer. Emit one
             * combined record while retaining separate summary counters. */
            const int report_header_flags =
                (eoh_missing && strmh->ego_eoh_missing <= 8) || (stream_error && strmh->ego_error_headers <= 8);
            if(report_header_flags) {
                _uvc_ego_report(strmh,
                                "type=header_flags id=%llu transfer=%u payload_len=%zu header_len=%zu flags=0x%02x "
                                "eoh_missing=%u stream_error=%u fid=%u eof=%u pts=%u scr=%u eoh=%u action=%s prefix=%02x%02x%02x%02x",
                                (unsigned long long)strmh->ego_trace_id, strmh->ego_transfer, payload_len, header_len, header_info,
                                eoh_missing, stream_error, header_info & UVC_STREAM_FID ? 1 : 0, header_info & UVC_STREAM_EOF ? 1 : 0,
                                header_info & UVC_STREAM_PTS ? 1 : 0, header_info & UVC_STREAM_SCR ? 1 : 0,
                                header_info & UVC_STREAM_EOH ? 1 : 0, stream_error ? "drop_frame" : "continue",
                                payload[0], payload[1], payload_len >= 3 ? payload[2] : 0, payload_len >= 4 ? payload[3] : 0);
            }
        }

        if(stream_error) {
            strmh->dropping_frame = 1;
            _uvc_reset_assembly(strmh);
            if(strmh->ego_trace_enabled)
                _uvc_ego_snapshot_header(strmh, &strmh->ego_header_trace.rejected, payload, payload_len);
            UVC_DEBUG("bad packet: error bit set");
            return;
        }

        if(strmh->fid != (header_info & 1)) {
            if(strmh->dropping_frame) {
                strmh->dropping_frame = 0;
                _uvc_reset_assembly(strmh);
            }
            else if(strmh->got_bytes != 0) {
                /* The frame ID bit was flipped without EOF. Publish the
                 * completed data as the legacy implementation did. */
                _uvc_swap_buffers(strmh, header_info, 1);
            }
        }

        strmh->fid = header_info & 1;

        if((header_info & (1 << 2)) && variable_offset + 4 <= header_len) {
            strmh->pts = DW_TO_INT(payload + variable_offset);
            variable_offset += 4;
        }

        if((header_info & (1 << 3)) && variable_offset + 6 <= header_len) {
            /** @todo read the SOF token counter */
            strmh->last_scr = DW_TO_INT(payload + variable_offset);
            variable_offset += 6;
        }

        if(header_len > variable_offset) {
            // Metadata is attached to header
            // JDRN-1846 解决linux 开关流metadata内存越界crash问题
            size_t meta_size = strmh->meta_got_bytes + header_len - variable_offset;
            if(meta_size <= LIBUVC_XFER_META_BUF_SIZE) {
                memcpy(strmh->meta_outbuf + strmh->meta_got_bytes, payload + variable_offset, header_len - variable_offset);
                strmh->meta_got_bytes += header_len - variable_offset;
            }
        }
    }

    if(data_len > 0 && !strmh->dropping_frame) {
        // bugfix：USB不稳定或带宽不足时会丢包，有概率会丢到EOF包，导致strmh->got_bytes过大，memcpy越界
        if(strmh->got_bytes <= strmh->frame_buf_capacity && data_len <= strmh->frame_buf_capacity - strmh->got_bytes) {
            memcpy(strmh->outbuf + strmh->got_bytes, payload + header_len, data_len);
            strmh->got_bytes += data_len;
        }
        else {
            /* A malformed frame must not wrap into the next pool slot. */
            strmh->dropping_frame = 1;
            _uvc_reset_assembly(strmh);
        }

        if(!strmh->dropping_frame && (header_info & (1 << 1))) {
            /* The EOF bit is set, so publish the complete frame */
            _uvc_swap_buffers(strmh, header_info, 0);
        }
    }

    if((header_info & (1 << 1)) && strmh->dropping_frame) {
        strmh->dropping_frame = 0;
        _uvc_reset_assembly(strmh);
    }
}

/** @internal
 * @brief Stream transfer callback
 *
 * Processes stream, places frames into buffer, signals listeners
 * (such as user callback thread and any polling thread) on new frame
 *
 * @param transfer Active transfer
 */

static uint64_t _uvc_diagnostic_time_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void uvc_stream_set_diagnostic_callback(uvc_stream_handle_t *strmh, uvc_stream_diagnostic_callback_t cb, void *user_ptr) {
    strmh->diagnostic_cb   = cb;
    strmh->diagnostic_user = user_ptr;
}

void uvc_stream_log_diagnostics(uvc_stream_handle_t *strmh, const char *reason) {
    char     message[1024];
    uint64_t now;
    /* Retry counters share diagnostic_mutex; never acquire cb_mutex here. */
    if(!strmh->diagnostic_cb)
        return;
    if(pthread_mutex_trylock(&strmh->diagnostic_mutex) != 0) {
        strmh->diagnostic_cb(UVC_DIAG_DEBUG, "UVC diagnostics busy: submission or diagnostic update in progress", strmh->diagnostic_user);
        return;
    }
    now = _uvc_diagnostic_time_ms();
    snprintf(message, sizeof(message),
             "UVC diagnostics reason=%s stream=%p bus=%u address=%u endpoint=0x%02x "
             "active=%u inflight=%u submits=%llu submit_failures=%llu callbacks=%llu "
             "status[completed,error,timeout,cancelled,stall,no_device,overflow]=[%llu,%llu,%llu,%llu,%llu,%llu,%llu] "
             "retry_parked=%u retry_submits=%llu retry_successes=%llu retry_max_recovery_ms=%llu "
             "now_ms=%llu last_submit_ms=%llu last_callback_ms=%llu",
             reason, (void *)strmh, libusb_get_bus_number(strmh->devh->dev->usb_dev), libusb_get_device_address(strmh->devh->dev->usb_dev),
             strmh->stream_if->bEndpointAddress, strmh->diagnostic_active, strmh->diagnostic_inflight, (unsigned long long)strmh->diagnostic_submits,
             (unsigned long long)strmh->diagnostic_submit_failures, (unsigned long long)strmh->diagnostic_callbacks,
             (unsigned long long)strmh->diagnostic_status[0], (unsigned long long)strmh->diagnostic_status[1], (unsigned long long)strmh->diagnostic_status[2],
             (unsigned long long)strmh->diagnostic_status[3], (unsigned long long)strmh->diagnostic_status[4], (unsigned long long)strmh->diagnostic_status[5],
             (unsigned long long)strmh->diagnostic_status[6], strmh->retry_parked_count, (unsigned long long)strmh->retry_submits,
             (unsigned long long)strmh->retry_successes, (unsigned long long)strmh->retry_max_recovery_ms, (unsigned long long)now,
             (unsigned long long)strmh->diagnostic_last_submit_ms, (unsigned long long)strmh->diagnostic_last_callback_ms);
    pthread_mutex_unlock(&strmh->diagnostic_mutex);
    strmh->diagnostic_cb(UVC_DIAG_DEBUG, message, strmh->diagnostic_user);
}

/* Emit at most one summary per LIBUVC_RETRY_SUMMARY_INTERVAL_MS; stop/close flush any remainder.
 * Only diagnostic_mutex is acquired, so callers may already hold cb_mutex. */
static void _uvc_log_retry_summary(uvc_stream_handle_t *strmh, const char *reason, int force) {
    char     message[512];
    uint64_t now;
    if(!strmh->diagnostic_cb)
        return;
    pthread_mutex_lock(&strmh->diagnostic_mutex);
    now = _uvc_diagnostic_time_ms();
    if(!strmh->retry_log_started || (!force && now - strmh->retry_log_last_ms < LIBUVC_RETRY_SUMMARY_INTERVAL_MS)
       || (strmh->retry_log_failures == strmh->diagnostic_submit_failures && strmh->retry_log_submits == strmh->retry_submits
           && strmh->retry_log_successes == strmh->retry_successes)) {
        pthread_mutex_unlock(&strmh->diagnostic_mutex);
        return;
    }
    snprintf(message, sizeof(message),
             "UVC retry summary reason=%s stream=%p submit_failures_delta=%llu retry_attempts_delta=%llu "
             "recovered_delta=%llu pending=%u active=%u inflight=%u max_recovery_ms=%llu",
             reason, (void *)strmh, (unsigned long long)(strmh->diagnostic_submit_failures - strmh->retry_log_failures),
             (unsigned long long)(strmh->retry_submits - strmh->retry_log_submits), (unsigned long long)(strmh->retry_successes - strmh->retry_log_successes),
             strmh->retry_parked_count, strmh->diagnostic_active, strmh->diagnostic_inflight, (unsigned long long)strmh->retry_max_recovery_ms);
    strmh->retry_log_last_ms   = now;
    strmh->retry_log_failures  = strmh->diagnostic_submit_failures;
    strmh->retry_log_submits   = strmh->retry_submits;
    strmh->retry_log_successes = strmh->retry_successes;
    pthread_mutex_unlock(&strmh->diagnostic_mutex);
    strmh->diagnostic_cb(UVC_DIAG_IMPORTANT, message, strmh->diagnostic_user);
}

/* Android commonly reports NO_MEM when the USB backend has reached its
 * transfer-resource limit. Repeating the same submit then only burns CPU and
 * cannot increase the number of in-flight requests, so retire that slot and
 * retry on the next stream start instead. Other platforms retain the existing
 * transient-retry behavior. */
static int _uvc_submit_is_transient(int ret) {
#ifdef __ANDROID__
    (void)ret;
    return 0;
#else
    return ret == LIBUSB_ERROR_NO_MEM;
#endif
}

static int _uvc_submit_should_report_failure(int ret) {
#ifdef __ANDROID__
    return ret != LIBUSB_ERROR_NO_MEM;
#else
    return !_uvc_submit_is_transient(ret);
#endif
}

static int _uvc_submit_stream_transfer(uvc_stream_handle_t *strmh, struct libusb_transfer *transfer) {
    int              ret;
    int              report_failure = 0;
    uvc_diag_level_t failure_level  = UVC_DIAG_WARN;
    char             message[256];
    /* Serialize accounting with callback entry: a completion can arrive before submit returns. */
    pthread_mutex_lock(&strmh->diagnostic_mutex);
    ret = libusb_submit_transfer(transfer);
    if(ret == 0) {
        strmh->diagnostic_submits++;
        strmh->diagnostic_inflight++;
        strmh->diagnostic_last_submit_ms = _uvc_diagnostic_time_ms();
    }
    else {
        strmh->diagnostic_submit_failures++;
        report_failure = _uvc_submit_should_report_failure(ret) || !strmh->retry_log_started;
        if(!strmh->retry_log_started) {
            /* Log the first failure in every build; later detail remains opt-in. */
            failure_level            = UVC_DIAG_IMPORTANT;
            strmh->retry_log_started = 1;
            strmh->retry_log_last_ms = _uvc_diagnostic_time_ms();
        }
    }
    pthread_mutex_unlock(&strmh->diagnostic_mutex);
    if(report_failure && strmh->diagnostic_cb) {
        snprintf(message, sizeof(message), "UVC submit failed stream=%p transfer=%p endpoint=0x%02x ret=%d (%s)%s", (void *)strmh, (void *)transfer,
                 transfer->endpoint, ret, libusb_error_name(ret), _uvc_submit_is_transient(ret) ? " transient, keeping transfer for retry" : "");
        strmh->diagnostic_cb(failure_level, message, strmh->diagnostic_user);
    }
    return ret;
}

static void _uvc_diagnostic_retire(uvc_stream_handle_t *strmh) {
    unsigned int active;
    pthread_mutex_lock(&strmh->diagnostic_mutex);
    if(strmh->diagnostic_active)
        strmh->diagnostic_active--;
    active = strmh->diagnostic_active;
    pthread_mutex_unlock(&strmh->diagnostic_mutex);
    /* Snapshot is emitted by the caller after it releases cb_mutex; emitting it here
     * would deadlock when this runs inside _uvc_retire_slot under cb_mutex. */
    if(strmh->running && strmh->diagnostic_cb && active == 0)
        strmh->diagnostic_cb(UVC_DIAG_CRITICAL, "UVC transfer queue exhausted while stream is running", strmh->diagnostic_user);
}

static void _uvc_diagnostic_callback_entry(uvc_stream_handle_t *strmh, struct libusb_transfer *transfer) {
    uint64_t now;
    int      report;
    char     message[256];
    now = _uvc_diagnostic_time_ms();
    pthread_mutex_lock(&strmh->diagnostic_mutex);
    strmh->diagnostic_callbacks++;
    if(strmh->diagnostic_inflight)
        strmh->diagnostic_inflight--;
    if((unsigned int)transfer->status < 7)
        strmh->diagnostic_status[transfer->status]++;
    strmh->diagnostic_last_callback_ms = now;
    report                             = now - strmh->diagnostic_last_report_ms >= 1000;
    if(report)
        strmh->diagnostic_last_report_ms = now;
    pthread_mutex_unlock(&strmh->diagnostic_mutex);
    if(!strmh->diagnostic_cb)
        return;
    /* Cancellation during stop is expected; transient statuses remain visible in the summary. */
    if(strmh->running
       && (transfer->status == LIBUSB_TRANSFER_ERROR || transfer->status == LIBUSB_TRANSFER_CANCELLED || transfer->status == LIBUSB_TRANSFER_NO_DEVICE)) {
        snprintf(message, sizeof(message), "UVC transfer retired stream=%p transfer=%p endpoint=0x%02x status=%d (%s) actual_length=%d running=1",
                 (void *)strmh, (void *)transfer, transfer->endpoint, transfer->status, libusb_error_name(transfer->status), transfer->actual_length);
        strmh->diagnostic_cb(UVC_DIAG_WARN, message, strmh->diagnostic_user);
    }
    if(report) {
        _uvc_log_retry_summary(strmh, "periodic", 0);
        uvc_stream_log_diagnostics(strmh, "periodic");
    }
}

/* May be called with or without cb_mutex held, including the callback's fast-path check.
 * Writers hold cb_mutex then diagnostic_mutex; never take these in reverse order. */
static unsigned int _uvc_retry_pending_count(uvc_stream_handle_t *strmh) {
    unsigned int count;
    pthread_mutex_lock(&strmh->diagnostic_mutex);
    count = strmh->retry_parked_count;
    pthread_mutex_unlock(&strmh->diagnostic_mutex);
    return count;
}

/* Index of the slot owning this transfer, or -1. cb_mutex must be held. */
static int _uvc_slot_of(uvc_stream_handle_t *strmh, struct libusb_transfer *transfer) {
    int i;
    for(i = 0; i < (int)strmh->actual_transfer_buff_num; i++) {
        if(strmh->transfers[i] == transfer)
            return i;
    }
    return -1;
}

/* Release one slot's transfer and buffer exactly once. cb_mutex must be held. */
static void _uvc_retire_slot(uvc_stream_handle_t *strmh, int slot) {
    struct libusb_transfer *transfer = strmh->transfers[slot];
    if(transfer == NULL)
        return;
    if(strmh->retry_parked[slot]) {
        strmh->retry_parked[slot] = 0;
        pthread_mutex_lock(&strmh->diagnostic_mutex);
        if(strmh->retry_parked_count)
            strmh->retry_parked_count--;
        pthread_mutex_unlock(&strmh->diagnostic_mutex);
    }
    free(transfer->buffer);
    libusb_free_transfer(transfer);
    strmh->transfers[slot] = NULL;
    _uvc_diagnostic_retire(strmh);
}

/* Park a slot for a later retry, keeping its transfer and buffer, so recovery needs no
 * new allocation. cb_mutex must be held. */
static void _uvc_park_slot_for_retry(uvc_stream_handle_t *strmh, int slot) {
    uint64_t now = _uvc_diagnostic_time_ms();
    uint64_t delay;
    if(!strmh->retry_parked[slot]) {
        strmh->retry_parked[slot]           = 1;
        strmh->retry_attempts[slot]         = 0;
        strmh->retry_first_failure_ms[slot] = now;
        pthread_mutex_lock(&strmh->diagnostic_mutex);
        strmh->retry_parked_count++;
        pthread_mutex_unlock(&strmh->diagnostic_mutex);
    }
    strmh->retry_attempts[slot]++;
    if(now - strmh->retry_first_failure_ms[slot] >= LIBUVC_RETRY_FAST_WINDOW_MS) {
        /* No longer brief: keep trying, but slowly, rather than giving up. */
        delay = LIBUVC_RETRY_SLOW_INTERVAL_MS;
    }
    else {
        uint32_t shift = strmh->retry_attempts[slot] - 1;
        if(shift > 5)
            shift = 5;
        delay = (uint64_t)1 << shift;
        if(delay > LIBUVC_RETRY_BACKOFF_MAX_MS)
            delay = LIBUVC_RETRY_BACKOFF_MAX_MS;
    }
    strmh->retry_due_ms[slot] = now + delay;
}

/* Resubmit slots parked by an earlier transient failure. Driven by completion callbacks,
 * which arrive on the bus schedule, so a parked slot is retried within about one
 * transfer period while anything is still in flight. Never blocks or sleeps.
 *
 * cb_mutex must be held, and the caller must still own a live transfer: staying inside
 * its critical section keeps a concurrent stop from closing the handle underneath us. */
static void _uvc_retry_parked_slots_locked(uvc_stream_handle_t *strmh) {
    int      slot;
    int      submitted = 0;
    int      alive = 0, parked = 0, stalled = 0;
    uint64_t now;
    char     message[256];

    if(_uvc_retry_pending_count(strmh) == 0)
        return;

    now = _uvc_diagnostic_time_ms();
    for(slot = 0; slot < (int)strmh->actual_transfer_buff_num; slot++) {
        struct libusb_transfer *transfer = strmh->transfers[slot];
        int                     ret;
        if(transfer == NULL || !strmh->retry_parked[slot])
            continue;
        if(submitted >= LIBUVC_RETRY_MAX_PER_CALLBACK || now < strmh->retry_due_ms[slot])
            continue;

        pthread_mutex_lock(&strmh->diagnostic_mutex);
        strmh->retry_submits++;
        pthread_mutex_unlock(&strmh->diagnostic_mutex);
        ret = _uvc_submit_stream_transfer(strmh, transfer);
        submitted++;
        if(ret == 0) {
            uint64_t elapsed          = now - strmh->retry_first_failure_ms[slot];
            strmh->retry_parked[slot] = 0;
            unsigned int still_parked;
            strmh->retry_attempts[slot] = 0;
            pthread_mutex_lock(&strmh->diagnostic_mutex);
            if(strmh->retry_parked_count)
                strmh->retry_parked_count--;
            strmh->retry_successes++;
            if(elapsed > strmh->retry_max_recovery_ms)
                strmh->retry_max_recovery_ms = elapsed;
            still_parked = strmh->retry_parked_count;
            pthread_mutex_unlock(&strmh->diagnostic_mutex);
            if(still_parked == 0)
                _uvc_log_retry_summary(strmh, "recovered", 0);
        }
        else if(_uvc_submit_is_transient(ret)) {
            _uvc_park_slot_for_retry(strmh, slot);
        }
        else {
            _uvc_retire_slot(strmh, slot);
        }
    }

    /* Nothing left in flight to drive further retries. Report it, rate limited. */
    for(slot = 0; slot < (int)strmh->actual_transfer_buff_num; slot++) {
        if(strmh->transfers[slot] == NULL)
            continue;
        alive++;
        if(strmh->retry_parked[slot])
            parked++;
    }
    if(alive > 0 && alive == parked && now - strmh->retry_last_stall_report_ms >= 1000) {
        strmh->retry_last_stall_report_ms = now;
        stalled                           = 1;
    }

    if(stalled && strmh->diagnostic_cb) {
        snprintf(message, sizeof(message), "UVC transfer queue temporarily empty stream=%p parked=%d of %d: no completion left to drive recovery",
                 (void *)strmh, parked, alive);
        strmh->diagnostic_cb(UVC_DIAG_CRITICAL, message, strmh->diagnostic_user);
    }
}

void LIBUSB_CALL _uvc_stream_callback(struct libusb_transfer *transfer) {
    uvc_stream_handle_t *strmh = transfer->user_data;

    if(strmh->ego_trace_enabled) {
        ++strmh->ego_transfer;
        strmh->ego_requested = (uint32_t)transfer->length;
        if(transfer->status == LIBUSB_TRANSFER_CANCELLED) {
            ++strmh->ego_cancelled_completions;
        }
        else if(transfer->status != LIBUSB_TRANSFER_COMPLETED) {
            ++strmh->ego_failed_completions;
        }
        else if(transfer->actual_length == 0) {
            ++strmh->ego_zero_completions;
        }
        else {
            if(transfer->actual_length == transfer->length)
                ++strmh->ego_full_completions;
            if(transfer->actual_length % 512 == 0)
                ++strmh->ego_multiple_completions;
        }
    }

    int resubmit = 1;
    _uvc_diagnostic_callback_entry(strmh, transfer);

    switch(transfer->status) {
    case LIBUSB_TRANSFER_COMPLETED:
        if(transfer->num_iso_packets == 0) {
            /* This is a bulk mode transfer, so it just has one payload transfer */
            _uvc_process_payload(strmh, transfer->buffer, transfer->actual_length);
        }
        else {
            /* This is an isochronous mode transfer, so each packet has a payload transfer */
            int packet_id;

            for(packet_id = 0; packet_id < transfer->num_iso_packets; ++packet_id) {
                uint8_t                             *pktbuf;
                struct libusb_iso_packet_descriptor *pkt;

                pkt = transfer->iso_packet_desc + packet_id;

                if(pkt->status != 0) {
                    UVC_DEBUG("bad packet (isochronous transfer); status: %d", pkt->status);
                    continue;
                }

                pktbuf = libusb_get_iso_packet_buffer_simple(transfer, packet_id);

                _uvc_process_payload(strmh, pktbuf, pkt->actual_length);
            }
        }
        break;
    case LIBUSB_TRANSFER_CANCELLED:
    case LIBUSB_TRANSFER_ERROR:
    case LIBUSB_TRANSFER_NO_DEVICE: {
        int slot;
        UVC_DEBUG("not retrying transfer, status = %d", transfer->status);
        pthread_mutex_lock(&strmh->cb_mutex);

        /* Mark transfer as deleted. */
        slot = _uvc_slot_of(strmh, transfer);
        if(slot < 0) {
            UVC_DEBUG("transfer %p not found; not freeing!", transfer);
        }
        else {
            UVC_DEBUG("Freeing transfer %d (%p)", slot, transfer);
            _uvc_retire_slot(strmh, slot);
        }

        resubmit = 0;

        pthread_cond_broadcast(&strmh->cb_cond);
        pthread_mutex_unlock(&strmh->cb_mutex);

        break;
    }
    case LIBUSB_TRANSFER_TIMED_OUT:
    case LIBUSB_TRANSFER_STALL:
    case LIBUSB_TRANSFER_OVERFLOW:
        UVC_DEBUG("retrying transfer, status = %d", transfer->status);
        break;
    }

    if(resubmit) {
        if(strmh->running) {
            int libusbRet = _uvc_submit_stream_transfer(strmh, transfer);
            /* Lock only when there is bookkeeping to do or a parked slot to retry. */
            if(libusbRet < 0 || _uvc_retry_pending_count(strmh) > 0) {
                pthread_mutex_lock(&strmh->cb_mutex);

                if(libusbRet < 0) {
                    int slot = _uvc_slot_of(strmh, transfer);
                    if(slot < 0) {
                        UVC_DEBUG("failed transfer %p not found; not freeing!", transfer);
                    }
                    else if(_uvc_submit_is_transient(libusbRet)) {
                        /* Keep it: a later completion resubmits it. */
                        _uvc_park_slot_for_retry(strmh, slot);
                    }
                    else {
                        UVC_DEBUG("Freeing failed transfer %d (%p)", slot, transfer);
                        _uvc_retire_slot(strmh, slot);
                    }
                }

                if(strmh->running) {
                    _uvc_retry_parked_slots_locked(strmh);
                }

                pthread_cond_broadcast(&strmh->cb_cond);
                pthread_mutex_unlock(&strmh->cb_mutex);
            }
        }
        else {
            int slot;
            pthread_mutex_lock(&strmh->cb_mutex);

            /* Mark transfer as deleted. */
            slot = _uvc_slot_of(strmh, transfer);
            if(slot < 0) {
                UVC_DEBUG("orphan transfer %p not found; not freeing!", transfer);
            }
            else {
                UVC_DEBUG("Freeing orphan transfer %d (%p)", slot, transfer);
                _uvc_retire_slot(strmh, slot);
            }

            pthread_cond_broadcast(&strmh->cb_cond);
            pthread_mutex_unlock(&strmh->cb_mutex);
        }
    }
}

/** Begin streaming video from the camera into the callback function.
 * @ingroup streaming
 *
 * @param devh UVC device
 * @param ctrl Control block, processed using {uvc_probe_stream_ctrl} or
 *             {uvc_get_stream_ctrl_format_size}
 * @param cb   User callback function. See {uvc_frame_callback_t} for restrictions.
 * @param flags Stream setup flags, currently undefined. Set this to zero. The lower bit
 * is reserved for backward compatibility.
 */
uvc_error_t uvc_start_streaming(uvc_device_handle_t *devh, uvc_stream_ctrl_t *ctrl, uvc_frame_callback_t *cb, void *user_ptr, uint8_t flags) {
    uvc_error_t          ret;
    uvc_stream_handle_t *strmh;

    ret = uvc_stream_open_ctrl(devh, &strmh, ctrl);
    if(ret != UVC_SUCCESS)
        return ret;

    strmh->actual_transfer_buff_num = LIBUVC_NUM_TRANSFER_BUFS;

    ret = uvc_stream_start(strmh, cb, user_ptr, flags);

    if(ret != UVC_SUCCESS) {
        /* uvc_stream_start does not close the stream handle on failure. */
        uvc_stream_close(strmh);
        return ret;
    }

    return UVC_SUCCESS;
}

uvc_error_t uvc_start_streaming_A(uvc_device_handle_t *devh, uvc_stream_ctrl_t *ctrl, uvc_frame_callback_t *cb, void *user_ptr, uint8_t flags, int32_t bufNum) {
    uvc_error_t          ret;
    uvc_stream_handle_t *strmh;

    ret = uvc_stream_open_ctrl(devh, &strmh, ctrl);
    if(ret != UVC_SUCCESS)
        return ret;

    strmh->actual_transfer_buff_num = LIBUVC_NUM_TRANSFER_BUFS;
    if(bufNum > 0 && bufNum <= LIBUVC_NUM_TRANSFER_BUFS) {
        strmh->actual_transfer_buff_num = bufNum;
    }

    ret = uvc_stream_start(strmh, cb, user_ptr, flags);
    if(ret != UVC_SUCCESS) {
        /* uvc_stream_start does not close the stream handle on failure. */
        uvc_stream_close(strmh);
        return ret;
    }

    return UVC_SUCCESS;
}

/** Begin streaming video from the camera into the callback function.
 * @ingroup streaming
 *
 * @deprecated The stream type (bulk vs. isochronous) will be determined by the
 * type of interface associated with the uvc_stream_ctrl_t parameter, regardless
 * of whether the caller requests isochronous streaming. Please switch to
 * uvc_start_streaming().
 *
 * @param devh UVC device
 * @param ctrl Control block, processed using {uvc_probe_stream_ctrl} or
 *             {uvc_get_stream_ctrl_format_size}
 * @param cb   User callback function. See {uvc_frame_callback_t} for restrictions.
 */
uvc_error_t uvc_start_iso_streaming(uvc_device_handle_t *devh, uvc_stream_ctrl_t *ctrl, uvc_frame_callback_t *cb, void *user_ptr) {
    return uvc_start_streaming(devh, ctrl, cb, user_ptr, 0);
}

static uvc_stream_handle_t *_uvc_get_stream_by_interface(uvc_device_handle_t *devh, int interface_idx) {
    uvc_stream_handle_t *strmh;

    DL_FOREACH(devh->streams, strmh) {
        if(strmh->stream_if->bInterfaceNumber == interface_idx)
            return strmh;
    }

    return NULL;
}

static uvc_streaming_interface_t *_uvc_get_stream_if(uvc_device_handle_t *devh, int interface_idx) {
    uvc_streaming_interface_t *stream_if;

    DL_FOREACH(devh->info->stream_ifs, stream_if) {
        if(stream_if->bInterfaceNumber == interface_idx)
            return stream_if;
    }

    return NULL;
}

/** Open a new video stream.
 * @ingroup streaming
 *
 * @param devh UVC device
 * @param ctrl Control block, processed using {uvc_probe_stream_ctrl} or
 *             {uvc_get_stream_ctrl_format_size}
 */
uvc_error_t uvc_stream_open_ctrl(uvc_device_handle_t *devh, uvc_stream_handle_t **strmhp, uvc_stream_ctrl_t *ctrl) {
    /* Chosen frame and format descriptors */
    uvc_stream_handle_t       *strmh = NULL;
    uvc_streaming_interface_t *stream_if;
    uvc_error_t                ret;
    int                        interface_claimed = 0;
    int                        cb_mutex_initialized = 0;
    int                        diagnostic_mutex_initialized = 0;
    int                        cb_cond_initialized = 0;

    UVC_ENTER();

    if(_uvc_get_stream_by_interface(devh, ctrl->bInterfaceNumber) != NULL) {
        ret = UVC_ERROR_BUSY; /* Stream is already opened */
        goto fail;
    }

    stream_if = _uvc_get_stream_if(devh, ctrl->bInterfaceNumber);
    if(!stream_if) {
        ret = UVC_ERROR_INVALID_PARAM;
        goto fail;
    }

    strmh = calloc(1, sizeof(*strmh));
    if(!strmh) {
        ret = UVC_ERROR_NO_MEM;
        goto fail;
    }
    strmh->devh                    = devh;
    strmh->stream_if               = stream_if;
    strmh->frame.library_owns_data = 1;

    ret = uvc_claim_if(strmh->devh, strmh->stream_if->bInterfaceNumber);
    if(ret != UVC_SUCCESS)
        goto fail;
    interface_claimed = 1;

    ret = uvc_stream_ctrl(strmh, ctrl);
    if(ret != UVC_SUCCESS)
        goto fail;

    ret = _uvc_resolve_frame_capacity(strmh, &strmh->frame_buf_capacity);
    if(ret != UVC_SUCCESS)
        goto fail;
    strmh->fq_slot_count = _uvc_resolve_slot_count(strmh->frame_buf_capacity);
    if(strmh->fq_slot_count == 0) {
        ret = UVC_ERROR_NO_MEM;
        goto fail;
    }

    /* Set up bounded, mode-sized frame slots. */
    strmh->running = 0;
    for(int i = 0; i < strmh->fq_slot_count; ++i) {
        uvc_frame_slot_t *slot = &strmh->fq_slots[i];
        slot->buf = malloc(strmh->frame_buf_capacity);
        slot->meta_buf = malloc(LIBUVC_XFER_META_BUF_SIZE);
        slot->payload_header_buf = malloc(LIBUVC_XFER_PAYLOAD_HEADER_BUF_SIZE);
        if(!slot->buf || !slot->meta_buf || !slot->payload_header_buf) {
            ret = UVC_ERROR_NO_MEM;
            goto fail;
        }
        strmh->fq_free[strmh->fq_free_count++] = i;
    }
    _uvc_set_assembly_slot(strmh, strmh->fq_free[--strmh->fq_free_count]);

    if(pthread_mutex_init(&strmh->cb_mutex, NULL) != 0) {
        ret = UVC_ERROR_OTHER;
        goto fail;
    }
    cb_mutex_initialized = 1;
    if(pthread_mutex_init(&strmh->diagnostic_mutex, NULL) != 0) {
        ret = UVC_ERROR_OTHER;
        goto fail;
    }
    diagnostic_mutex_initialized = 1;
    if(pthread_cond_init(&strmh->cb_cond, NULL) != 0) {
        ret = UVC_ERROR_OTHER;
        goto fail;
    }
    cb_cond_initialized = 1;

    DL_APPEND(devh->streams, strmh);

    *strmhp = strmh;

    UVC_EXIT(0);
    return UVC_SUCCESS;

fail:
    if(strmh) {
        if(cb_cond_initialized)
            pthread_cond_destroy(&strmh->cb_cond);
        if(diagnostic_mutex_initialized)
            pthread_mutex_destroy(&strmh->diagnostic_mutex);
        if(cb_mutex_initialized)
            pthread_mutex_destroy(&strmh->cb_mutex);
        for(int i = 0; i < strmh->fq_slot_count; ++i) {
            free(strmh->fq_slots[i].buf);
            free(strmh->fq_slots[i].meta_buf);
            free(strmh->fq_slots[i].payload_header_buf);
        }
        if(interface_claimed)
            uvc_release_if(strmh->devh, strmh->stream_if->bInterfaceNumber);
        free(strmh);
    }
    UVC_EXIT(ret);
    return ret;
}

/** Begin streaming video from the stream into the callback function.
 * @ingroup streaming
 *
 * @param strmh UVC stream
 * @param cb   User callback function. See {uvc_frame_callback_t} for restrictions.
 * @param flags Stream setup flags, currently undefined. Set this to zero. The lower bit
 * is reserved for backward compatibility.
 */
uvc_error_t uvc_stream_start(uvc_stream_handle_t *strmh, uvc_frame_callback_t *cb, void *user_ptr, uint8_t flags) {
    (void)flags;
    /* USB interface we'll be using */
    const struct libusb_interface *interface;
    int                            interface_id;
    char                           isochronous;
    uvc_frame_desc_t              *frame_desc;
    uvc_format_desc_t             *format_desc;
    uvc_stream_ctrl_t             *ctrl;
    uvc_error_t                    ret;
    /* Total amount of data per transfer */
    size_t                  total_transfer_size = 0;
    struct libusb_transfer *transfer;
    uint32_t                transfer_id;

    ctrl = &strmh->cur_ctrl;

    UVC_ENTER();

    if(strmh->running) {
        UVC_EXIT(UVC_ERROR_BUSY);
        return UVC_ERROR_BUSY;
    }

    strmh->running  = 1;
    strmh->seq      = 1;
    strmh->fid      = 0;
    strmh->pts      = 0;
    strmh->last_scr = 0;
    strmh->dropping_frame = 0;
    strmh->fq_ready_head = 0;
    strmh->fq_ready_tail = 0;
    strmh->fq_ready_count = 0;
    strmh->fq_free_count = 0;
    strmh->fq_dropped = 0;
    strmh->fq_dropped_queue_full = 0;
    strmh->fq_ready_high_watermark = 0;
    for(int i = 0; i < strmh->fq_slot_count; ++i) {
        strmh->fq_slots[i].bytes = 0;
        strmh->fq_slots[i].meta_bytes = 0;
        strmh->fq_slots[i].payload_header_bytes = 0;
        strmh->fq_free[strmh->fq_free_count++] = i;
    }
    _uvc_set_assembly_slot(strmh, strmh->fq_free[--strmh->fq_free_count]);

    frame_desc = uvc_find_frame_desc_stream(strmh, ctrl->bFormatIndex, ctrl->bFrameIndex);
    if(!frame_desc) {
        ret = UVC_ERROR_INVALID_PARAM;
        goto fail;
    }
    format_desc = frame_desc->parent;

    strmh->frame_format = uvc_frame_format_for_guid(format_desc->guidFormat);
    if(strmh->frame_format == UVC_FRAME_FORMAT_UNKNOWN) {
        ret = UVC_ERROR_NOT_SUPPORTED;
        goto fail;
    }

    // Get the interface that provides the chosen format and frame configuration
    interface_id = strmh->stream_if->bInterfaceNumber;
    interface    = &strmh->devh->info->config->interface[interface_id];

    /* A VS interface uses isochronous transfers iff it has multiple altsettings.
     * (UVC 1.5: 2.4.3. VideoStreaming Interface) */
    isochronous = interface->num_altsetting > 1;

    if(strmh->ego_trace_id != 0) {
        const int speed = libusb_get_device_speed(libusb_get_device(strmh->devh->usb_devh));
        const struct libusb_interface_descriptor *alt = interface->num_altsetting > 0 ? &interface->altsetting[0] : NULL;
        unsigned int packet_size = 0;
        int bulk_in = 0;
        for(int i = 0; alt && i < alt->bNumEndpoints; ++i) {
            const struct libusb_endpoint_descriptor *ep = &alt->endpoint[i];
            if(ep->bEndpointAddress == format_desc->parent->bEndpointAddress) {
                packet_size = ep->wMaxPacketSize & 0x07ff;
                bulk_in = (ep->bEndpointAddress & LIBUSB_ENDPOINT_IN) && ((ep->bmAttributes & 3) == LIBUSB_TRANSFER_TYPE_BULK);
                break;
            }
        }
        /* Some Android file-descriptor-backed handles do not report link speed. */
        const int inferred_high_speed = speed == LIBUSB_SPEED_UNKNOWN && packet_size == 512;
        strmh->ego_trace_enabled = !isochronous && bulk_in && (speed == LIBUSB_SPEED_HIGH || inferred_high_speed)
                                   && strmh->cur_ctrl.dwMaxPayloadTransferSize == 16384;
        strmh->ego_transfer = strmh->ego_requested = 0;
        strmh->ego_zero_completions = strmh->ego_full_completions = strmh->ego_multiple_completions = strmh->ego_failed_completions = 0;
        strmh->ego_cancelled_completions = 0;
        strmh->ego_bad_length = strmh->ego_invalid_layout = strmh->ego_error_headers = strmh->ego_eoh_missing = 0;
        memset(&strmh->ego_header_trace, 0, sizeof(strmh->ego_header_trace));
        if(strmh->diagnostic_cb) {
            char message[384];
            snprintf(message, sizeof(message),
                     "EGO_UVC_OPEN id=%llu eye=%s stream=%p endpoint=0x%02x libusb_speed=%d usb2_high=%u high_speed_inferred=%u "
                     "bulk_in=%u isochronous=%u "
                     "max_packet=%u max_payload=%u trace_enabled=%u",
                     (unsigned long long)strmh->ego_trace_id, strmh->ego_trace_is_right ? "right" : "left",
                     (void *)strmh, format_desc->parent->bEndpointAddress, speed,
                     (unsigned int)(speed == LIBUSB_SPEED_HIGH), (unsigned int)inferred_high_speed,
                     (unsigned int)bulk_in, (unsigned int)isochronous,
                     packet_size, strmh->cur_ctrl.dwMaxPayloadTransferSize, (unsigned int)strmh->ego_trace_enabled);
            strmh->diagnostic_cb(UVC_DIAG_IMPORTANT, message, strmh->diagnostic_user);
        }
    }

    if(isochronous) {
        /* For isochronous streaming, we choose an appropriate altsetting for the endpoint
         * and set up several transfers */
        const struct libusb_interface_descriptor *altsetting = 0;
        const struct libusb_endpoint_descriptor  *endpoint   = 0;
        /* The greatest number of bytes that the device might provide, per packet, in this
         * configuration */
        size_t config_bytes_per_packet;
        /* Number of packets per transfer */
        size_t packets_per_transfer = 0;
        /* Size of packet transferable from the chosen endpoint */
        size_t endpoint_bytes_per_packet = 0;
        /* Index of the altsetting */
        int alt_idx, ep_idx;

        config_bytes_per_packet = strmh->cur_ctrl.dwMaxPayloadTransferSize;

        /* Go through the altsettings and find one whose packets are at least
         * as big as our format's maximum per-packet usage. Assume that the
         * packet sizes are increasing. */
        for(alt_idx = 0; alt_idx < interface->num_altsetting; alt_idx++) {
            altsetting                = interface->altsetting + alt_idx;
            endpoint_bytes_per_packet = 0;

            /* Find the endpoint with the number specified in the VS header */
            for(ep_idx = 0; ep_idx < altsetting->bNumEndpoints; ep_idx++) {
                endpoint = altsetting->endpoint + ep_idx;

                struct libusb_ss_endpoint_companion_descriptor *ep_comp = 0;
                libusb_get_ss_endpoint_companion_descriptor(NULL, endpoint, &ep_comp);
                if(ep_comp) {
                    endpoint_bytes_per_packet = ep_comp->wBytesPerInterval;
                    libusb_free_ss_endpoint_companion_descriptor(ep_comp);
                    break;
                }
                else {
                    if(endpoint->bEndpointAddress == format_desc->parent->bEndpointAddress) {
                        endpoint_bytes_per_packet = endpoint->wMaxPacketSize;
                        // wMaxPacketSize: [unused:2 (multiplier-1):3 size:11]
                        endpoint_bytes_per_packet = (endpoint_bytes_per_packet & 0x07ff) * (((endpoint_bytes_per_packet >> 11) & 3) + 1);
                        break;
                    }
                }
            }

            if(endpoint_bytes_per_packet >= config_bytes_per_packet) {
                /* Transfers will be at most one frame long: Divide the maximum frame size
                 * by the size of the endpoint and round up */
                packets_per_transfer = (ctrl->dwMaxVideoFrameSize + endpoint_bytes_per_packet - 1) / endpoint_bytes_per_packet;

                /* But keep a reasonable limit: Otherwise we start dropping data */
                if(packets_per_transfer > 32)
                    packets_per_transfer = 32;

                total_transfer_size = packets_per_transfer * endpoint_bytes_per_packet;
                break;
            }
        }

        /* If we searched through all the altsettings and found nothing usable */
        if(alt_idx == interface->num_altsetting) {
            ret = UVC_ERROR_INVALID_MODE;
            goto fail;
        }

        /* Select the altsetting */
        ret = libusb_set_interface_alt_setting(strmh->devh->usb_devh, altsetting->bInterfaceNumber, altsetting->bAlternateSetting);
        if(ret != UVC_SUCCESS) {
            UVC_DEBUG("libusb_set_interface_alt_setting failed");
            goto fail;
        }

        /* Set up the transfers */
        for(transfer_id = 0; transfer_id < strmh->actual_transfer_buff_num; ++transfer_id) {
            transfer                          = libusb_alloc_transfer(packets_per_transfer);
            strmh->transfers[transfer_id]     = transfer;
            strmh->transfer_bufs[transfer_id] = malloc(total_transfer_size);

            libusb_fill_iso_transfer(transfer, strmh->devh->usb_devh, format_desc->parent->bEndpointAddress, strmh->transfer_bufs[transfer_id],
                                     total_transfer_size, packets_per_transfer, _uvc_stream_callback, (void *)strmh, 6000);

            libusb_set_iso_packet_lengths(transfer, endpoint_bytes_per_packet);
        }
    }
    else {
        for(transfer_id = 0; transfer_id < strmh->actual_transfer_buff_num; ++transfer_id) {
            transfer                          = libusb_alloc_transfer(0);
            strmh->transfers[transfer_id]     = transfer;
            strmh->transfer_bufs[transfer_id] = malloc(strmh->cur_ctrl.dwMaxPayloadTransferSize);
            libusb_fill_bulk_transfer(transfer, strmh->devh->usb_devh, format_desc->parent->bEndpointAddress, strmh->transfer_bufs[transfer_id],
                                      strmh->cur_ctrl.dwMaxPayloadTransferSize, _uvc_stream_callback, (void *)strmh, 6000);
        }
    }

    strmh->diagnostic_active = strmh->actual_transfer_buff_num;
    strmh->user_cb           = cb;
    strmh->user_ptr          = user_ptr;

    /* If the user wants it, set up a thread that calls the user's function
     * with the contents of each frame.
     */
    if(cb) {
        pthread_create(&strmh->cb_thread, NULL, _uvc_user_caller, (void *)strmh);
    }

    {
        /* Submit every slot. A transient failure parks its transfer instead of dropping
         * it, so the queue is not silently shortened. */
        int         submitted   = 0;
        uvc_error_t lastFailure = UVC_SUCCESS;

        for(transfer_id = 0; transfer_id < strmh->actual_transfer_buff_num; transfer_id++) {
            ret = _uvc_submit_stream_transfer(strmh, strmh->transfers[transfer_id]);
            if(ret == UVC_SUCCESS) {
                submitted++;
                continue;
            }
            UVC_DEBUG("libusb_submit_transfer failed: %d", ret);
            lastFailure = ret;
            pthread_mutex_lock(&strmh->cb_mutex);
            if(_uvc_submit_is_transient(ret)) {
                _uvc_park_slot_for_retry(strmh, transfer_id);
            }
            else {
                _uvc_retire_slot(strmh, transfer_id);
            }
            pthread_mutex_unlock(&strmh->cb_mutex);
        }

        if(submitted < (int)strmh->actual_transfer_buff_num && strmh->diagnostic_cb) {
            unsigned int parked, active;
            unsigned int retired;
            char         message[384];
            pthread_mutex_lock(&strmh->diagnostic_mutex);
            parked = strmh->retry_parked_count;
            active = strmh->diagnostic_active;
            pthread_mutex_unlock(&strmh->diagnostic_mutex);
            retired = strmh->actual_transfer_buff_num - active;
            snprintf(message, sizeof(message),
                     "UVC transfer setup degraded stream=%p endpoint=0x%02x type=%s target=%u submitted=%d active=%u parked=%u retired=%u "
                     "transfer_length=%zu last_error=%d (%s)",
                     (void *)strmh, format_desc->parent->bEndpointAddress, isochronous ? "iso" : "bulk", strmh->actual_transfer_buff_num,
                     submitted, active, parked, retired, isochronous ? total_transfer_size : (size_t)strmh->cur_ctrl.dwMaxPayloadTransferSize, lastFailure,
                     libusb_error_name(lastFailure));
            strmh->diagnostic_cb(UVC_DIAG_IMPORTANT, message, strmh->diagnostic_user);
        }

        if(submitted == 0) {
            /* Nothing in flight can drive a retry: roll back and report the failure. */
            int slot;
            pthread_mutex_lock(&strmh->cb_mutex);
            strmh->running = 0;
            for(slot = 0; slot < (int)strmh->actual_transfer_buff_num; slot++) {
                _uvc_retire_slot(strmh, slot);
            }
            pthread_cond_broadcast(&strmh->cb_cond);
            pthread_mutex_unlock(&strmh->cb_mutex);
            if(strmh->user_cb) {
                pthread_join(strmh->cb_thread, NULL);
            }
            /* Keep the handle: the caller owns it and will close it on the failure it
             * receives. Closing it here would free memory the caller still references. */
            _uvc_log_retry_summary(strmh, "start_failed", 1);
            ret = lastFailure;
            UVC_EXIT(ret);
            return ret;
        }
        ret = UVC_SUCCESS;
    }

    UVC_EXIT(ret);
    return ret;
fail:
    strmh->running = 0;
    UVC_EXIT(ret);
    return ret;
}

/** Begin streaming video from the stream into the callback function.
 * @ingroup streaming
 *
 * @deprecated The stream type (bulk vs. isochronous) will be determined by the
 * type of interface associated with the uvc_stream_ctrl_t parameter, regardless
 * of whether the caller requests isochronous streaming. Please switch to
 * uvc_stream_start().
 *
 * @param strmh UVC stream
 * @param cb   User callback function. See {uvc_frame_callback_t} for restrictions.
 */
uvc_error_t uvc_stream_start_iso(uvc_stream_handle_t *strmh, uvc_frame_callback_t *cb, void *user_ptr) {
    return uvc_stream_start(strmh, cb, user_ptr, 0);
}

/** @internal
 * @brief User callback runner thread
 * @note There should be at most one of these per currently streaming device
 * @param arg Device handle
 */
void *_uvc_user_caller(void *arg) {
    uvc_stream_handle_t *strmh = (uvc_stream_handle_t *)arg;

    do {
        pthread_mutex_lock(&strmh->cb_mutex);

        while(strmh->running && strmh->fq_ready_count == 0) {
            pthread_cond_wait(&strmh->cb_cond, &strmh->cb_mutex);
        }

        if(!strmh->running && strmh->fq_ready_count == 0) {
            pthread_mutex_unlock(&strmh->cb_mutex);
            break;
        }

        int slot_idx = strmh->fq_ready[strmh->fq_ready_head];
        uvc_frame_slot_t *slot = &strmh->fq_slots[slot_idx];
        uvc_frame_t callback_frame;
        uvc_frame_desc_t *frame_desc;

        strmh->fq_ready_head = (strmh->fq_ready_head + 1) % strmh->fq_slot_count;
        strmh->fq_ready_count--;
        memset(&callback_frame, 0, sizeof(callback_frame));
        frame_desc = uvc_find_frame_desc(strmh->devh, strmh->cur_ctrl.bFormatIndex, strmh->cur_ctrl.bFrameIndex);
        if(frame_desc) {
            callback_frame.library_owns_data = 0;
            callback_frame.frame_format = strmh->frame_format;
            callback_frame.width = frame_desc->wWidth;
            callback_frame.height = frame_desc->wHeight;
            callback_frame.step = (strmh->frame_format == UVC_FRAME_FORMAT_BGR) ? callback_frame.width * 3
                                : (strmh->frame_format == UVC_FRAME_FORMAT_YUYV) ? callback_frame.width * 2
                                : (strmh->frame_format == UVC_FRAME_FORMAT_NV12) ? callback_frame.width : 0;
            /* The slot remains valid only until this callback returns. */
            callback_frame.data = slot->buf;
            callback_frame.data_bytes = slot->bytes;
            callback_frame.metadata = slot->meta_buf;
            callback_frame.metadata_bytes = slot->meta_bytes;
            callback_frame.payload_header = slot->payload_header_buf;
            callback_frame.payload_header_bytes = slot->payload_header_bytes;
            callback_frame.sequence = slot->seq;
            callback_frame.pts = slot->pts;
            callback_frame.capture_time_finished = slot->capture_time_finished;
        }

        pthread_mutex_unlock(&strmh->cb_mutex);
        if(frame_desc) {
            if(strmh->ego_trace_enabled)
                strmh->ego_callback_header_trace = &slot->ego_header_trace;
            strmh->user_cb(&callback_frame, strmh->user_ptr);
            strmh->ego_callback_header_trace = NULL;
        }

        pthread_mutex_lock(&strmh->cb_mutex);
        strmh->fq_free[strmh->fq_free_count++] = slot_idx;
        pthread_cond_broadcast(&strmh->cb_cond);
        pthread_mutex_unlock(&strmh->cb_mutex);
    } while(1);

    return NULL;
}

/** @internal
 * @brief Populate the fields of a frame to be handed to user code
 * must be called with stream cb lock held!
 */
uvc_error_t _uvc_populate_frame(uvc_stream_handle_t *strmh, const uvc_frame_slot_t *slot) {
    uvc_frame_t      *frame = &strmh->frame;
    uvc_frame_desc_t *frame_desc;

    /** @todo this stuff that hits the main config cache should really happen
     * in start() so that only one thread hits these data. all of this stuff
     * is going to be reopen_on_change anyway
     */

    frame_desc = uvc_find_frame_desc(strmh->devh, strmh->cur_ctrl.bFormatIndex, strmh->cur_ctrl.bFrameIndex);
    if(!frame_desc)
        return UVC_ERROR_INVALID_MODE;

    frame->frame_format = strmh->frame_format;

    frame->width  = frame_desc->wWidth;
    frame->height = frame_desc->wHeight;

    switch(frame->frame_format) {
    case UVC_FRAME_FORMAT_BGR:
        frame->step = frame->width * 3;
        break;
    case UVC_FRAME_FORMAT_YUYV:
        frame->step = frame->width * 2;
        break;
    case UVC_FRAME_FORMAT_NV12:
        frame->step = frame->width;
        break;
    case UVC_FRAME_FORMAT_MJPEG:
        frame->step = 0;
        break;
    case UVC_FRAME_FORMAT_H264:
        frame->step = 0;
        break;
    default:
        frame->step = 0;
        break;
    }

    frame->sequence              = slot->seq;
    frame->pts                   = slot->pts;
    frame->capture_time_finished = slot->capture_time_finished;

    /* copy the image data from the hold buffer to the frame (unnecessary extra buf?) */
    if(strmh->polling_data_capacity < slot->bytes) {
        void *new_data = realloc(frame->data, slot->bytes);
        if(!new_data)
            return UVC_ERROR_NO_MEM;
        frame->data = new_data;
        strmh->polling_data_capacity = slot->bytes;
    }
    frame->data_bytes = slot->bytes;
    memcpy(frame->data, slot->buf, frame->data_bytes);

    if(slot->meta_bytes > 0) {
        if(strmh->polling_meta_capacity < slot->meta_bytes) {
            void *new_metadata = realloc(frame->metadata, slot->meta_bytes);
            if(!new_metadata)
                return UVC_ERROR_NO_MEM;
            frame->metadata = new_metadata;
            strmh->polling_meta_capacity = slot->meta_bytes;
        }
        frame->metadata_bytes = slot->meta_bytes;
        memcpy(frame->metadata, slot->meta_buf, frame->metadata_bytes);
    }
    else
        frame->metadata_bytes = 0;

    if(slot->payload_header_bytes > 0) {
        if(strmh->polling_payload_header_capacity < slot->payload_header_bytes) {
            void *new_header = realloc(frame->payload_header, slot->payload_header_bytes);
            if(!new_header)
                return UVC_ERROR_NO_MEM;
            frame->payload_header = new_header;
            strmh->polling_payload_header_capacity = slot->payload_header_bytes;
        }
        frame->payload_header_bytes = slot->payload_header_bytes;
        memcpy(frame->payload_header, slot->payload_header_buf, frame->payload_header_bytes);
    }
    else
        frame->payload_header_bytes = 0;

    return UVC_SUCCESS;
}

/** Poll for a frame
 * @ingroup streaming
 *
 * @param devh UVC device
 * @param[out] frame Location to store pointer to captured frame (NULL on error)
 * @param timeout_us >0: Wait at most N microseconds; 0: Wait indefinitely; -1: return immediately
 */
uvc_error_t uvc_stream_get_frame(uvc_stream_handle_t *strmh, uvc_frame_t **frame, int32_t timeout_us) {
    time_t          add_secs;
    time_t          add_nsecs;
    struct timespec ts;
    struct timeval  tv;

    if(!strmh->running)
        return UVC_ERROR_INVALID_PARAM;

    if(strmh->user_cb)
        return UVC_ERROR_CALLBACK_EXISTS;

    pthread_mutex_lock(&strmh->cb_mutex);

    if(strmh->fq_ready_count == 0 && timeout_us != -1) {
        if(timeout_us == 0) {
            while(strmh->running && strmh->fq_ready_count == 0)
                pthread_cond_wait(&strmh->cb_cond, &strmh->cb_mutex);
        }
        else {
            add_secs   = timeout_us / 1000000;
            add_nsecs  = (timeout_us % 1000000) * 1000;
            ts.tv_sec  = 0;
            ts.tv_nsec = 0;

#if _POSIX_TIMERS > 0
            clock_gettime(CLOCK_REALTIME, &ts);
#else
            gettimeofday(&tv, NULL);
            ts.tv_sec  = tv.tv_sec;
            ts.tv_nsec = tv.tv_usec * 1000;
#endif

            ts.tv_sec += add_secs;
            ts.tv_nsec += add_nsecs;

            /* pthread_cond_timedwait FAILS with EINVAL if ts.tv_nsec > 1000000000 (1 billion)
             * Since we are just adding values to the timespec, we have to increment the seconds if nanoseconds is greater than 1 billion,
             * and then re-adjust the nanoseconds in the correct range.
             * */
            ts.tv_sec += ts.tv_nsec / 1000000000;
            ts.tv_nsec = ts.tv_nsec % 1000000000;

            while(strmh->running && strmh->fq_ready_count == 0) {
                int err = pthread_cond_timedwait(&strmh->cb_cond, &strmh->cb_mutex, &ts);
                switch(err) {
                case EINVAL:
                    *frame = NULL;
                    pthread_mutex_unlock(&strmh->cb_mutex);
                    return UVC_ERROR_OTHER;
                case ETIMEDOUT:
                    *frame = NULL;
                    pthread_mutex_unlock(&strmh->cb_mutex);
                    return UVC_ERROR_TIMEOUT;
                }
            }
        }
    }

    if(strmh->fq_ready_count == 0) {
        *frame = NULL;
        pthread_mutex_unlock(&strmh->cb_mutex);
        return UVC_SUCCESS;
    }

    int slot_idx = strmh->fq_ready[strmh->fq_ready_head];
    uvc_frame_slot_t *slot = &strmh->fq_slots[slot_idx];
    uvc_error_t ret;
    strmh->fq_ready_head = (strmh->fq_ready_head + 1) % strmh->fq_slot_count;
    strmh->fq_ready_count--;
    ret = _uvc_populate_frame(strmh, slot);
    strmh->fq_free[strmh->fq_free_count++] = slot_idx;
    if(ret != UVC_SUCCESS) {
        *frame = NULL;
        pthread_mutex_unlock(&strmh->cb_mutex);
        return ret;
    }
    *frame = &strmh->frame;

    pthread_mutex_unlock(&strmh->cb_mutex);

    return UVC_SUCCESS;
}

/** @brief Stop streaming video
 * @ingroup streaming
 *
 * Closes all streams, ends threads and cancels pollers
 *
 * @param devh UVC device
 */
void uvc_stop_streaming(uvc_device_handle_t *devh) {
    uvc_stream_handle_t *strmh, *strmh_tmp;

    DL_FOREACH_SAFE(devh->streams, strmh, strmh_tmp) {
        uvc_stream_close(strmh);
    }
}

static void _uvc_log_frame_pool_summary(uvc_stream_handle_t *strmh) {
    char     message[320];
    uint32_t dropped, queue_full_dropped, ready_high;
    int      slot_count;
    size_t   frame_capacity;

    if(!strmh->diagnostic_cb)
        return;

    pthread_mutex_lock(&strmh->cb_mutex);
    dropped = strmh->fq_dropped;
    queue_full_dropped = strmh->fq_dropped_queue_full;
    ready_high = strmh->fq_ready_high_watermark;
    slot_count = strmh->fq_slot_count;
    frame_capacity = strmh->frame_buf_capacity;
    pthread_mutex_unlock(&strmh->cb_mutex);

    snprintf(message, sizeof(message),
             "UVC frame pool summary stream=%p endpoint=0x%02x frame_capacity=%zu slots=%d dropped=%u queue_full_dropped=%u "
             "ready_high_watermark=%u",
             (void *)strmh, strmh->stream_if->bEndpointAddress, frame_capacity, slot_count, dropped, queue_full_dropped, ready_high);
    strmh->diagnostic_cb(UVC_DIAG_IMPORTANT, message, strmh->diagnostic_user);
    if(strmh->ego_trace_enabled) {
        snprintf(message, sizeof(message),
                 "EGO_UVC_HEADER_SUMMARY id=%llu transfers=%u full=%u positive_512_multiples=%u zero_completions=%u failed=%u cancelled=%u "
                 "bad_head_len=%u invalid_layout=%u err_headers=%u eoh_missing=%u",
                 (unsigned long long)strmh->ego_trace_id, strmh->ego_transfer, strmh->ego_full_completions,
                 strmh->ego_multiple_completions, strmh->ego_zero_completions, strmh->ego_failed_completions, strmh->ego_cancelled_completions,
                  strmh->ego_bad_length, strmh->ego_invalid_layout, strmh->ego_error_headers, strmh->ego_eoh_missing);
        strmh->diagnostic_cb(UVC_DIAG_IMPORTANT, message, strmh->diagnostic_user);
    }
}

/** @brief Stop stream.
 * @ingroup streaming
 *
 * Stops stream, ends threads and cancels pollers
 *
 * @param devh UVC device
 */
uvc_error_t uvc_stream_stop(uvc_stream_handle_t *strmh) {
    uint32_t i;

    if(!strmh->running)
        return UVC_ERROR_INVALID_PARAM;

    strmh->running = 0;

    pthread_mutex_lock(&strmh->cb_mutex);
    _uvc_log_retry_summary(strmh, "before_stop", 1);

    for(i = 0; i < strmh->actual_transfer_buff_num; i++) {
        if(strmh->transfers[i] != NULL) {
            int res;
            if(strmh->retry_parked[i]) {
                /* No kernel request, so no cancellation arrives: release it here or the
                 * wait below never ends. */
                _uvc_retire_slot(strmh, i);
                continue;
            }
            res = libusb_cancel_transfer(strmh->transfers[i]);
            // 增加LIBUSB_ERROR_NO_DEVICE状态的判断，解决Android7平台贾维斯设备开流状态下热拔插概率性
            // 出现EventHandle线程无法退出的问题
            if(res < 0 && res != LIBUSB_ERROR_NOT_FOUND && res != LIBUSB_ERROR_NO_DEVICE && res != LIBUSB_ERROR_OTHER) {
                _uvc_retire_slot(strmh, i);
            }
        }
    }

    /* Wait for transfers to complete/cancel */
    do {
        int pending = 0;
        for(i = 0; i < strmh->actual_transfer_buff_num; i++) {
            if(strmh->transfers[i] == NULL)
                continue;
            if(strmh->retry_parked[i]) {
                /* Parked by a callback after the cancel pass above: nothing will complete
                 * for it, so release it instead of waiting forever. */
                _uvc_retire_slot(strmh, i);
                continue;
            }
            pending = 1;
        }
        if(!pending)
            break;
        pthread_cond_wait(&strmh->cb_cond, &strmh->cb_mutex);
    } while(1);
    _uvc_log_retry_summary(strmh, "stopped", 1);
    // Kick the user thread awake
    pthread_cond_broadcast(&strmh->cb_cond);
    pthread_mutex_unlock(&strmh->cb_mutex);

    /** @todo stop the actual stream, camera side? */

    if(strmh->user_cb) {
        /* wait for the thread to stop (triggered by
         * LIBUSB_TRANSFER_CANCELLED transfer) */
        pthread_join(strmh->cb_thread, NULL);
    }

    _uvc_log_frame_pool_summary(strmh);

    return UVC_SUCCESS;
}

/** @brief Close stream.
 * @ingroup streaming
 *
 * Closes stream, frees handle and all streaming resources.
 *
 * @param strmh UVC stream handle
 */
void uvc_stream_close(uvc_stream_handle_t *strmh) {
    if(strmh->running)
        uvc_stream_stop(strmh);

    uvc_release_if(strmh->devh, strmh->stream_if->bInterfaceNumber);

    if(strmh->frame.data)
        free(strmh->frame.data);

    if (strmh->frame.metadata)
        free(strmh->frame.metadata);

    if (strmh->frame.payload_header)
        free(strmh->frame.payload_header);
    for(int i = 0; i < strmh->fq_slot_count; ++i) {
        free(strmh->fq_slots[i].buf);
        free(strmh->fq_slots[i].meta_buf);
        free(strmh->fq_slots[i].payload_header_buf);
    }

    pthread_cond_destroy(&strmh->cb_cond);
    pthread_mutex_destroy(&strmh->cb_mutex);
    pthread_mutex_destroy(&strmh->diagnostic_mutex);

    DL_DELETE(strmh->devh->streams, strmh);
    free(strmh);
}
