// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.
#pragma once
#include "ISdcardFileServiceManager.hpp"
#include "exception/ObException.hpp"
#include <json/json.h>
#include <set>
#include <sstream>
#include <utility>

namespace libobsensor {
inline SdcardUploadTaskListResult parseSdcardUploadTaskList(const std::string &body) {
    if(body.size() > 1024U * 1024U) THROW_INVALID_DATA_EXCEPTION("Upload-task list exceeds the 1 MiB response limit");
    Json::Value root;
    std::string errors;
    Json::CharReaderBuilder reader;
    reader["collectComments"] = false;
    reader["allowComments"] = false;
    reader["failIfExtra"] = true;
    reader["rejectDupKeys"] = true;
    std::istringstream input(body);
    if(!Json::parseFromStream(reader, input, &root, &errors) || !root.isObject() || !root["code"].isInt()) {
        THROW_INVALID_DATA_EXCEPTION("Upload-task list: invalid JSON response or missing code");
    }
    if(root["code"].asInt() != 0) {
        std::string message = root["msg"].isString() ? root["msg"].asString() : "firmware error";
        if(message.size() > 256) message = message.substr(0, 256) + "...";
        THROW_IO_EXCEPTION("Upload-task list rejected: " + message);
    }
    // Refuse partial lists rather than removing missing tasks from the UI.
    for(const char *field : { "hasMore", "truncated" }) {
        if(root.isMember(field) && (!root[field].isBool() || root[field].asBool())) {
            THROW_INVALID_DATA_EXCEPTION("Upload-task list must be complete, not truncated or paginated");
        }
    }
    const auto &tasks = root["tasks"];
    if(!tasks.isArray() || tasks.size() > 4096) {
        THROW_INVALID_DATA_EXCEPTION("Upload-task list: missing tasks array or more than 4096 tasks");
    }
    SdcardUploadTaskListResult result;
    result.tasks.reserve(tasks.size());
    std::set<std::string> ids;
    for(const auto &item : tasks) {
        if(!item.isObject() || !item["taskId"].isString() || !item["fileName"].isString()
           || !item["status"].isString() || !item["percent"].isInt()) {
            THROW_INVALID_DATA_EXCEPTION("Upload-task list: missing or invalid task fields");
        }
        SdcardUploadTaskInfo task;
        task.taskId = item["taskId"].asString();
        task.filePath = item["fileName"].asString();
        const std::string status = item["status"].asString();
        task.percent = item["percent"].asInt();
        if(task.taskId.empty() || task.taskId.size() > 1024 || task.taskId.find('\0') != std::string::npos
           || task.filePath.empty() || task.filePath.size() > 4096 || task.filePath.find('\0') != std::string::npos
           || !ids.insert(task.taskId).second || task.percent < 0 || task.percent > 100
           || (status != "pending" && status != "uploading" && status != "done")
           || (status == "pending" && task.percent != 0) || (status == "done" && task.percent != 100)) {
            THROW_INVALID_DATA_EXCEPTION("Upload-task list: invalid/duplicate task id, path, state or progress");
        }
        if(item.isMember("md5") && !item["md5"].isString()) {
            THROW_INVALID_DATA_EXCEPTION("Upload-task list: md5 must be a Base64 string when present");
        }
        if(status == "done") {
            task.state = OB_SDCARD_UPLOAD_TASK_DONE;
            task.md5Base64 = item.get("md5", "").asString();
            if(task.md5Base64.size() > 128 || task.md5Base64.find('\0') != std::string::npos) {
                THROW_INVALID_DATA_EXCEPTION("Upload-task list: invalid MD5 string");
            }
        }
        else {
            task.state = status == "pending" ? OB_SDCARD_UPLOAD_TASK_PENDING : OB_SDCARD_UPLOAD_TASK_UPLOADING;
        }
        result.tasks.push_back(std::move(task));
    }
    return result;
}
} // namespace libobsensor
