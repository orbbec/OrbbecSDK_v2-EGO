// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include <string>
#include <vector>

namespace cos_bridge {

class ExchangeFile {
public:
    explicit ExchangeFile(const std::vector<std::string> &lines);
    ~ExchangeFile();
    ExchangeFile(const ExchangeFile &) = delete;
    ExchangeFile &operator=(const ExchangeFile &) = delete;

    const std::string &path() const { return path_; }

private:
    std::string path_;
};

std::string toUtf8(const std::string &text);
void run(const std::string &operation, const std::string &sessionFile, const std::string &exchangePath = {});

}  // namespace cos_bridge
