// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include <cstdint>

namespace libobsensor {
namespace usbSdcardFileService {

#pragma pack(push, 1)
struct SdcardFilePathRequestHeader { uint16_t pathLength; };
struct SdcardFileStatResponse {
    uint8_t exists;
    uint8_t isDirectory;
    uint64_t sizeBytes;
    uint8_t hasDuration;
    uint64_t durationMs;
    uint8_t reserved[21];
};
struct SdcardFileListRequestHeader { uint16_t pathLength; uint8_t recursive; };
struct SdcardFileListResponseHeader { uint32_t entryCount; uint8_t reserved[12]; };
struct SdcardFileListEntryHeader { uint16_t nameLength; uint8_t isDirectory; uint64_t sizeBytes; };
struct SdcardFileUploadStartRequestHeader { uint16_t pathLength; uint16_t urlLength; };
struct SdcardFileUploadStartResponse { uint64_t taskId; uint8_t reserved[8]; };
struct SdcardFileUploadStatusRequest { uint64_t taskId; uint8_t reserved[16]; };
struct SdcardFileUploadStatusResponseHeader {
    uint8_t taskState;
    uint8_t uploadErrorCode;
    uint32_t percent;
    uint64_t totalBytes;
    uint64_t sentBytes;
    uint16_t messageLength;
    char md5Base64[24];
};
#pragma pack(pop)

static_assert(sizeof(SdcardFilePathRequestHeader) == 2, "Unexpected SD-card path request header size");
static_assert(sizeof(SdcardFileStatResponse) == 40, "Unexpected SD-card stat response size");
static_assert(sizeof(SdcardFileListRequestHeader) == 3, "Unexpected SD-card list request header size");
static_assert(sizeof(SdcardFileListResponseHeader) == 16, "Unexpected SD-card list response header size");
static_assert(sizeof(SdcardFileListEntryHeader) == 11, "Unexpected SD-card list entry header size");
static_assert(sizeof(SdcardFileUploadStartRequestHeader) == 4, "Unexpected SD-card upload start request header size");
static_assert(sizeof(SdcardFileUploadStartResponse) == 16, "Unexpected SD-card upload start response size");
static_assert(sizeof(SdcardFileUploadStatusRequest) == 24, "Unexpected SD-card upload status request size");
static_assert(sizeof(SdcardFileUploadStatusResponseHeader) == 48, "Unexpected SD-card upload status response header size");

enum class UsbUploadTaskState : uint8_t { Pending = 0, Uploading = 1, Done = 2, Failed = 3, Cancelled = 4 };
enum class UsbUploadTaskErrorCode : uint8_t {
    None = 0, ConnectFailed = 1, NetworkError = 2, RemoteRejected = 3, Timeout = 4, LocalIoError = 5, Cancelled = 6
};

}  // namespace usbSdcardFileService
}  // namespace libobsensor
