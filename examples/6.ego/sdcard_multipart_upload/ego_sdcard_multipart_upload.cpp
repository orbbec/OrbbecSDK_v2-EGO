// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include <libobsensor/ObSensor.hpp>

#include "CosPythonBridge.hpp"

#include <cstdlib>
#include <exception>
#include <fstream>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr uint16_t kDevicePort = 8090;
constexpr uint32_t kCosMaxParts = 10000;
const char kSessionVersion[] = "ego-sdcard-multipart-v1";

struct UploadSession {
    std::string deviceSerial;
    std::string orderId;
    std::string region;
    std::string bucket;
    std::string objectKey;
    std::string cloudUploadId;
    uint32_t partCount = 0;
};

std::string readRequiredLine(std::istream &input, const char *error) {
    std::string value;
    std::getline(input, value);
    if(!value.empty() && value.back() == '\r') {
        value.pop_back();
    }
    if(!input || value.empty()) {
        throw std::runtime_error(error);
    }
    return value;
}

UploadSession readSession(const std::string &sessionFile) {
    std::ifstream input(sessionFile);
    if(!input) {
        throw std::runtime_error("Cannot open session file: " + sessionFile);
    }
    const auto incomplete = "Incomplete session file";
    if(readRequiredLine(input, incomplete) != kSessionVersion) {
        throw std::runtime_error("Unrecognized session file format");
    }
    UploadSession session;
    session.deviceSerial = readRequiredLine(input, incomplete);
    session.orderId = readRequiredLine(input, incomplete);
    session.region = readRequiredLine(input, incomplete);
    session.bucket = readRequiredLine(input, incomplete);
    session.objectKey = readRequiredLine(input, incomplete);
    session.cloudUploadId = readRequiredLine(input, incomplete);
    const auto count = readRequiredLine(input, incomplete);
    if(count.size() > 5 || count.find_first_not_of("0123456789") != std::string::npos) {
        throw std::runtime_error("Invalid part count in session file");
    }
    session.partCount = static_cast<uint32_t>(std::stoul(count));
    if(session.partCount == 0 || session.partCount > kCosMaxParts) {
        throw std::runtime_error("Invalid part count in session file");
    }
    return session;
}

std::shared_ptr<ob::DataAcquisitionDevice> openDevice(ob::Context &context, const std::string &transport, const std::string &serial) {
    std::shared_ptr<ob::Device> raw;
    if(transport == "usb" || transport.compare(0, 4, "usb:") == 0) {
        const auto requestedSerial = transport == "usb" ? serial : transport.substr(4);
        if(transport != "usb" && requestedSerial.empty()) {
            throw std::runtime_error("usb: requires a device serial number");
        }
        auto devices = context.queryDeviceList();
        uint32_t selected = devices->getCount();
        for(uint32_t i = 0; i < devices->getCount(); ++i) {
            const auto *type = devices->getConnectionType(i);
            if(!type || std::string(type).compare(0, 3, "USB") != 0) {
                continue;
            }
            const auto *deviceSerial = devices->getSerialNumber(i);
            if(requestedSerial.empty() || (deviceSerial && requestedSerial == deviceSerial)) {
                if(selected != devices->getCount()) {
                    throw std::runtime_error("Multiple USB devices found. Select one with usb:SERIAL");
                }
                selected = i;
            }
        }
        if(selected == devices->getCount()) {
            throw std::runtime_error("No matching USB device found");
        }
        raw = devices->getDevice(selected);
    }
    else if(transport.compare(0, 4, "net:") == 0 && transport.size() > 4) {
        raw = context.createNetDevice(transport.c_str() + 4, kDevicePort);
    }
    else {
        throw std::runtime_error("Use usb, usb:SERIAL or net:IP to select the device");
    }

    if(!serial.empty()) {
        const auto info = raw->getDeviceInfo();
        const auto *connectedSerial = info->getSerialNumber();
        if(!connectedSerial || serial != connectedSerial) {
            throw std::runtime_error("Connected device does not match the session's device serial");
        }
    }
    auto device = ob::DataAcquisitionDevice::fromDevice(raw);
    if(!device->isSdcardMultipartUploadSupported()) {
        throw std::runtime_error("SD-card multipart upload requires a supported EGO-series device and firmware 1.2.14 or later");
    }
    return device;
}

void checkDeviceStatus(const ob_sdcard_upload_result *result, const char *operation) {
    if(!result) {
        throw std::runtime_error(std::string(operation) + " returned no device result");
    }
    if(result->status.code != 0) {
        throw std::runtime_error(std::string(operation) + " failed (device code " + std::to_string(result->status.code) + ")");
    }
}

void submitUpload(const ob::DataAcquisitionDevice &device, const std::string &sessionFile, const std::string &sdPath,
                  const std::string &objectKey) {
    if(objectKey.empty() || objectKey.find_first_of("\r\n") != std::string::npos) {
        throw std::runtime_error("The COS object key must be a nonempty single line");
    }
    const auto deviceInfo = device.getDeviceInfo();
    const auto *serial = deviceInfo->getSerialNumber();
    if(!serial || !*serial) {
        throw std::runtime_error("Device serial is required for reconnecting to this upload");
    }
    const auto plan = device.getSdcardMultipartUploadPlan(sdPath);
    if(plan->part_count == 0 || plan->part_count > kCosMaxParts) {
        throw std::runtime_error("The upload plan exceeds the supported COS part count");
    }

    for(uint32_t i = 0; i < plan->part_count; ++i) {
        if(plan->parts[i].part_number != i + 1) {
            throw std::runtime_error("The upload plan must number parts consecutively starting at 1");
        }
    }
    UploadSession session;
    std::vector<std::string> urls;
    {
        const cos_bridge::ExchangeFile exchange({ serial, cos_bridge::toUtf8(objectKey), std::to_string(plan->part_count) });
        cos_bridge::run("prepare", sessionFile, exchange.path());
        session = readSession(sessionFile);
        if(session.deviceSerial != serial || session.partCount != plan->part_count) {
            throw std::runtime_error("COS session does not match the upload plan");
        }
        std::ifstream response(exchange.path());
        urls.reserve(session.partCount);
        for(uint32_t i = 0; i < session.partCount; ++i) {
            auto url = readRequiredLine(response, "COS helper returned too few signed URLs");
            if(url.compare(0, 8, "https://") != 0) {
                throw std::runtime_error("COS helper returned a URL without HTTPS");
            }
            urls.push_back(std::move(url));
        }
        std::string extra;
        if(std::getline(response, extra)) {
            throw std::runtime_error("COS helper returned too many signed URLs");
        }
    }
    std::vector<ob_sdcard_upload_signed_part> signedParts;
    signedParts.reserve(session.partCount);
    for(uint32_t i = 0; i < session.partCount; ++i) {
        signedParts.push_back({ plan->parts[i], OB_SDCARD_UPLOAD_PUT, urls[i].c_str(), nullptr, 0 });
    }

    std::cout << "Upload order: " << session.orderId << "\nSession file: " << sessionFile << std::endl;
    // Keep the session if submission is uncertain. The last batch may already be accepted.
    const auto result = device.submitSdcardUploadBatch(session.orderId, sdPath, plan->file_size, signedParts.data(), session.partCount);
    checkDeviceStatus(result.get(), "Submit upload plan");
    if(result->submit_state != OB_SDCARD_UPLOAD_SUBMIT_ACCEPTED) {
        throw std::runtime_error("Device has not confirmed the complete upload plan. Query using the saved session");
    }
    std::cout << "Device accepted " << session.partCount << " parts for background upload." << std::endl;
}

const char *phaseName(ob_sdcard_upload_phase phase) {
    switch(phase) {
    case OB_SDCARD_UPLOAD_PHASE_STAGING: return "staging";
    case OB_SDCARD_UPLOAD_PHASE_QUEUED: return "queued";
    case OB_SDCARD_UPLOAD_PHASE_UPLOADING: return "uploading";
    case OB_SDCARD_UPLOAD_PHASE_READY_TO_MERGE: return "ready to merge";
    case OB_SDCARD_UPLOAD_PHASE_FAILED: return "failed";
    case OB_SDCARD_UPLOAD_PHASE_CANCELLED: return "cancelled";
    default: return "unknown";
    }
}

struct UploadSummary {
    ob_sdcard_upload_phase phase;
    uint64_t totalBytes;
};

UploadSummary querySummary(const ob::DataAcquisitionDevice &device, const UploadSession &session, bool watch) {
    const ob_sdcard_upload_query_options once{ false, nullptr, 0 };
    std::promise<UploadSummary> finished;
    auto summary = finished.get_future();
    const auto query = device.querySdcardMultipartUpload(session.orderId,
        [&](const ob_sdcard_upload_result *result, const ob_error *error, bool finalUpdate) {
            try {
                if(error) {
                    throw std::runtime_error(ob_error_get_message(error));
                }
                checkDeviceStatus(result, "Query upload");
                std::cout << phaseName(result->phase) << " | " << result->succeeded_parts << '/' << result->total_parts
                          << " parts | " << result->uploaded_bytes << '/' << result->total_bytes << " bytes";
                if(result->task_error.code != 0) {
                    std::cout << " | task error " << result->task_error.code;
                }
                std::cout << std::endl;
                if(finalUpdate) {
                    finished.set_value({ result->phase, result->total_bytes });
                }
            }
            catch(...) {
                finished.set_exception(std::current_exception());
            }
        }, watch ? nullptr : &once);
    return summary.get();
}

std::map<uint32_t, std::string> fetchEtags(const ob::DataAcquisitionDevice &device, const UploadSession &session) {
    std::map<uint32_t, std::string> etags;
    std::set<std::string> seenTokens;
    std::string token;
    do {
        const ob_sdcard_upload_query_options page{ true, token.empty() ? nullptr : token.c_str(), 0 };
        std::promise<std::string> finished;
        auto next = finished.get_future();
        const auto query = device.querySdcardMultipartUpload(session.orderId,
            [&](const ob_sdcard_upload_result *result, const ob_error *error, bool) {
                try {
                    if(error) {
                        throw std::runtime_error(ob_error_get_message(error));
                    }
                    checkDeviceStatus(result, "Query part results");
                    if(result->phase != OB_SDCARD_UPLOAD_PHASE_READY_TO_MERGE || result->total_parts != session.partCount) {
                        throw std::runtime_error("Device part results do not match the saved upload session");
                    }
                    for(uint32_t i = 0; i < result->part_count; ++i) {
                        const auto &part = result->parts[i];
                        if(part.state != OB_SDCARD_UPLOAD_PART_SUCCEEDED || !part.etag || !*part.etag
                           || part.part_number == 0 || part.part_number > session.partCount
                           || !etags.emplace(part.part_number, part.etag).second) {
                            throw std::runtime_error("Invalid or duplicate uploaded part result");
                        }
                    }
                    finished.set_value(result->next_page_token ? result->next_page_token : "");
                }
                catch(...) {
                    finished.set_exception(std::current_exception());
                }
            }, &page);
        token = next.get();
        if(!token.empty() && !seenTokens.insert(token).second) {
            throw std::runtime_error("Device returned a repeated page token");
        }
    } while(!token.empty());
    if(etags.size() != session.partCount) {
        throw std::runtime_error("Missing uploaded part results");
    }
    return etags;
}

void completeUpload(const ob::DataAcquisitionDevice &device, const std::string &sessionFile, const UploadSession &session) {
    const auto summary = querySummary(device, session, false);
    if(summary.phase != OB_SDCARD_UPLOAD_PHASE_READY_TO_MERGE) {
        throw std::runtime_error("Wait for the device to finish uploading all parts before completing the COS session");
    }
    const auto etags = fetchEtags(device, session);
    std::vector<std::string> request{ std::to_string(summary.totalBytes) };
    request.reserve(etags.size() + 1);
    for(const auto &part : etags) {
        request.push_back(part.second);
    }
    const cos_bridge::ExchangeFile exchange(request);
    cos_bridge::run("complete", sessionFile, exchange.path());
    std::cout << "COS object size verified: " << summary.totalBytes << " bytes." << std::endl;
}

void cancelUpload(const ob::DataAcquisitionDevice &device, const std::string &sessionFile, const UploadSession &session) {
    const auto result = device.cancelSdcardMultipartUpload(session.orderId);
    checkDeviceStatus(result.get(), "Cancel upload");
    if(result->phase != OB_SDCARD_UPLOAD_PHASE_CANCELLED) {
        throw std::runtime_error("Device cancellation is pending. Query the same session to confirm before COS cleanup");
    }
    cos_bridge::run("abort", sessionFile);
    std::cout << "Device upload cancelled and COS session aborted." << std::endl;
}

void printUsage() {
    std::cout << "Usage:\n"
                 "  ob_ego_sdcard_multipart_upload submit DEVICE SESSION_FILE SD_PATH COS_OBJECT_KEY\n"
                 "  ob_ego_sdcard_multipart_upload query|watch|complete|cancel DEVICE SESSION_FILE\n"
                 "DEVICE: usb, usb:SERIAL or net:IP (port 8090).\n"
                 "SD_PATH is relative to the device SD card. Use a fresh SESSION_FILE for submit.\n"
                 "submit, complete and cancel use the Tencent COS Python SDK and TENCENT_COS_* variables.\n";
}

}  // namespace

int main(int argc, char **argv) try {
    if(argc == 1 || (argc == 2 && std::string(argv[1]) == "--help")) {
        printUsage();
        return EXIT_SUCCESS;
    }
    const std::string command = argv[1];
    const bool submit = command == "submit";
    if((submit && argc != 6)
       || (!submit && (argc != 4 || (command != "query" && command != "watch" && command != "complete" && command != "cancel")))) {
        printUsage();
        return EXIT_FAILURE;
    }
    const std::string sessionFile = argv[3];
    const auto session = submit ? UploadSession{} : readSession(sessionFile);
    ob::Context context;
    ob::Context::setLoggerToConsole(OB_LOG_SEVERITY_WARN);
    auto device = openDevice(context, argv[2], session.deviceSerial);

    if(submit) {
        submitUpload(*device, sessionFile, argv[4], argv[5]);
    }
    else if(command == "complete") {
        completeUpload(*device, sessionFile, session);
    }
    else if(command == "cancel") {
        cancelUpload(*device, sessionFile, session);
    }
    else {
        const auto phase = querySummary(*device, session, command == "watch").phase;
        if(phase == OB_SDCARD_UPLOAD_PHASE_FAILED || phase == OB_SDCARD_UPLOAD_PHASE_CANCELLED) {
            return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}
catch(const ob::Error &error) {
    std::cerr << error.what() << std::endl;
    return EXIT_FAILURE;
}
catch(const std::exception &error) {
    std::cerr << error.what() << std::endl;
    return EXIT_FAILURE;
}
