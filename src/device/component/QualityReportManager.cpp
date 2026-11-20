// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "QualityReportManager.hpp"
#include "exception/ObException.hpp"
#include "logger/Logger.hpp"
#include "utils/alg_write_flash_crc.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace libobsensor {
namespace {

constexpr uint32_t headerSize     = 24;
constexpr uint32_t indexEntrySize = 10;
constexpr uint32_t maxFileCount   = 10000;
constexpr uint32_t maxNameSize    = 255;
constexpr uint32_t maxFileSize    = 16 * 1024 * 1024;
constexpr uint32_t maxPackageSize = 256 * 1024 * 1024;

inline uint16_t readU16(const uint8_t *data) {
    return static_cast<uint16_t>(data[0] | (static_cast<uint16_t>(data[1]) << 8));
}

inline uint32_t readU32(const uint8_t *data) {
    return static_cast<uint32_t>(readU16(data)) | (static_cast<uint32_t>(readU16(data + 2)) << 16);
}

bool isValidUtf8(const std::string &text) {
    for(size_t offset = 0; offset < text.size();) {
        const auto first = static_cast<uint8_t>(text[offset++]);
        if(first < 0x80) {
            continue;
        }
        const size_t tail = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if(first < 0xc2 || first > 0xf4 || tail > text.size() - offset) {
            return false;
        }
        const auto second = static_cast<uint8_t>(text[offset]);
        if((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) || (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) {
            return false;
        }
        for(size_t i = 0; i < tail; ++i) {
            if((static_cast<uint8_t>(text[offset++]) & 0xc0) != 0x80) {
                return false;
            }
        }
    }
    return true;
}

bool isReportName(const std::string &name) {
    if(name.size() <= 5 || name.compare(name.size() - 5, 5, ".json") != 0 || !isValidUtf8(name)) {
        return false;
    }
    if(std::any_of(name.begin(), name.end(), [](unsigned char ch) { return ch < 32 || ch == 127 || std::strchr("<>:\"/\\|?*", ch) != nullptr; })) {
        return false;
    }
    auto stem = name.substr(0, name.find('.'));
    while(!stem.empty() && stem.back() == ' ') {
        stem.pop_back();
    }
    for(auto &ch: stem) {
        if(ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    if(stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" || stem == "CONIN$" || stem == "CONOUT$") {
        return false;
    }
    if(stem.compare(0, 3, "COM") == 0 || stem.compare(0, 3, "LPT") == 0) {
        const auto suffix = stem.substr(3);
        if((suffix.size() == 1 && suffix[0] >= '1' && suffix[0] <= '9') || suffix == "\xc2\xb9" || suffix == "\xc2\xb2" || suffix == "\xc2\xb3") {
            return false;
        }
    }
    return true;
}

struct Report {
    std::string name;
    uint32_t    size = 0;
};

class ReportStream {
public:
    ReportStream(ob_quality_report_packet_callback callback, void *userData) : callback_(callback), userData_(userData) {}

    void consume(OBDataTranState state, OBDataChunk *chunk) {
        if(state == DATA_TRAN_STAT_DONE) {
            if(!chunk || chunk->size != 0 || chunk->offset != total_ || chunk->fullDataSize != total_ || consumed_ != total_ || !indexParsed_
               || currentReport_ != reports_.size()) {
                throw std::runtime_error("Incomplete quality report package");
            }
            if(crc_ != expectedCrc_) {
                throw std::runtime_error("Quality report package CRC32 mismatch");
            }
            finished_ = true;
            return;
        }
        if(state != DATA_TRAN_STAT_TRANSFERRING || !chunk || !chunk->data || chunk->size == 0 || chunk->offset != consumed_) {
            throw std::runtime_error("Invalid quality report data chunk");
        }
        if(consumed_ == 0) {
            total_ = chunk->fullDataSize;
        }
        if(total_ < headerSize || total_ > maxPackageSize || chunk->fullDataSize != total_ || chunk->size > total_ - consumed_) {
            throw std::runtime_error("Invalid quality report transfer size");
        }

        auto data      = chunk->data;
        auto remaining = chunk->size;
        if(consumed_ < headerSize) {
            const auto count = (std::min)(remaining, headerSize - consumed_);
            std::memcpy(header_ + consumed_, data, count);
            consumed_ += count;
            data += count;
            remaining -= count;
            if(consumed_ < headerSize) {
                return;
            }
            parseHeader();
        }

        crc_ = alg_write_flash::CRC32(crc_, data, remaining);
        if(!indexParsed_) {
            const auto count = (std::min)(remaining, indexSize_ - static_cast<uint32_t>(index_.size()));
            index_.insert(index_.end(), data, data + count);
            consumed_ += count;
            data += count;
            remaining -= count;
            if(index_.size() != indexSize_) {
                return;
            }
            parseIndex();
            indexParsed_ = true;
        }
        writeContent(data, remaining);
    }

    bool finished() const {
        return finished_;
    }

private:
    void parseHeader() {
        if(std::memcmp(header_, "QIRP", 4) != 0 || readU16(header_ + 4) != 1 || readU16(header_ + 6) != 0 || readU32(header_ + 16) != total_) {
            throw std::runtime_error("Invalid quality report package header");
        }
        fileCount_   = readU32(header_ + 8);
        indexSize_   = readU32(header_ + 12);
        expectedCrc_ = readU32(header_ + 20);
        if(fileCount_ > maxFileCount || indexSize_ > total_ - headerSize || indexSize_ < fileCount_ * (indexEntrySize + 1)
           || indexSize_ > fileCount_ * (indexEntrySize + maxNameSize)) {
            throw std::runtime_error("Invalid quality report index size");
        }
        index_.reserve(indexSize_);
    }

    void parseIndex() {
        uint32_t position       = 0;
        uint32_t expectedOffset = headerSize + indexSize_;
        reports_.reserve(fileCount_);
        for(uint32_t i = 0; i < fileCount_; ++i) {
            if(indexSize_ - position < indexEntrySize) {
                throw std::runtime_error("Truncated quality report index");
            }
            const auto entry    = index_.data() + position;
            const auto nameSize = readU16(entry);
            const auto size     = readU32(entry + 2);
            const auto offset   = readU32(entry + 6);
            position += indexEntrySize;
            if(nameSize == 0 || nameSize > maxNameSize || nameSize > indexSize_ - position || size == 0 || size > maxFileSize || offset != expectedOffset
               || size > total_ - expectedOffset) {
                throw std::runtime_error("Invalid quality report file range");
            }
            Report report;
            report.name.assign(reinterpret_cast<const char *>(index_.data() + position), nameSize);
            if(!isReportName(report.name) || (!reports_.empty() && reports_.back().name >= report.name)) {
                throw std::runtime_error("Invalid, duplicate, or unsorted quality report filename");
            }
            report.size = size;
            reports_.push_back(std::move(report));
            position += nameSize;
            expectedOffset += size;
        }
        if(position != indexSize_ || expectedOffset != total_) {
            throw std::runtime_error("Quality report index does not cover the package");
        }
    }

    void writeContent(const uint8_t *data, uint32_t remaining) {
        while(remaining > 0) {
            if(currentReport_ >= reports_.size()) {
                throw std::runtime_error("Extra bytes in quality report package");
            }
            const auto &report = reports_[currentReport_];
            const auto  name   = report.name.c_str();
            if(written_ == 0) {
                callback_(name, OB_QUALITY_REPORT_PACKET_BEGIN, nullptr, 0, "", userData_);
            }
            const auto count = (std::min)(remaining, report.size - written_);
            callback_(name, OB_QUALITY_REPORT_PACKET_DATA, data, count, "", userData_);
            consumed_ += count;
            written_ += count;
            data += count;
            remaining -= count;
            if(written_ == report.size) {
                callback_(name, OB_QUALITY_REPORT_PACKET_END, nullptr, 0, "", userData_);
                ++currentReport_;
                written_ = 0;
            }
        }
    }

    ob_quality_report_packet_callback callback_;
    void                             *userData_;
    std::vector<uint8_t>              index_;
    std::vector<Report>               reports_;
    uint8_t                           header_[headerSize]{};
    uint32_t                          total_         = 0;
    uint32_t                          consumed_      = 0;
    uint32_t                          fileCount_     = 0;
    uint32_t                          indexSize_     = 0;
    uint32_t                          expectedCrc_   = 0;
    uint32_t                          crc_           = 0;
    size_t                            currentReport_ = 0;
    uint32_t                          written_       = 0;
    bool                              indexParsed_   = false;
    bool                              finished_      = false;
};

}  // namespace

QualityReportManager::~QualityReportManager() noexcept {
    if(worker_.joinable()) {
        // On disconnect let the worker report the transport failure to the caller.
        worker_.join();
    }
}

void QualityReportManager::start(ob_quality_report_packet_callback callback, void *userData) {
    if(!callback) {
        THROW_INVALID_PARAM_EXCEPTION("Quality report callback is null");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if(worker_.joinable()) {
        THROW_RESOURCE_BUSY_EXCEPTION("Stop the current quality report export before starting another one");
    }
    cancelled_ = false;
    worker_    = std::thread(&QualityReportManager::exportReports, this, callback, userData);
}

void QualityReportManager::stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    if(worker_.joinable()) {
        if(worker_.get_id() == std::this_thread::get_id()) {
            THROW_WRONG_API_CALL_SEQUENCE_EXCEPTION("Cannot stop quality report export from its callback");
        }
        cancelled_ = true;
        worker_.join();
    }
}

void QualityReportManager::exportReports(ob_quality_report_packet_callback callback, void *userData) noexcept {
    const auto terminal = [&](ob_quality_report_packet_state state, const char *message) {
        if(!cancelled_) {
            try {
                callback("", state, nullptr, 0, message, userData);
            }
            catch(...) {
                LOG_WARN("Quality report export callback threw");
            }
        }
    };

    try {
        ReportStream       stream(callback, userData);
        std::exception_ptr parseError;
        getOwner()->getPropertyServer()->getRawData(
            OB_RAW_DATA_QUALITY_INSPECTION_REPORTS,
            [&](OBDataTranState state, OBDataChunk *chunk) {
                if(cancelled_) {
                    throw std::runtime_error("Quality report export cancelled");
                }
                if(state == DATA_TRAN_STAT_TRANSFERRING && chunk && chunk->fullDataSize > maxPackageSize) {
                    throw std::runtime_error("Quality report package exceeds the size limit");
                }
                if(!parseError) {
                    try {
                        stream.consume(state, chunk);
                    }
                    catch(...) {
                        // Keep receiving a bounded package so the existing accessor can send FINISH.
                        parseError = std::current_exception();
                    }
                }
            },
            PROP_ACCESS_USER);
        if(parseError) {
            std::rethrow_exception(parseError);
        }
        if(!stream.finished()) {
            throw std::runtime_error("Quality report export did not complete");
        }
        terminal(OB_QUALITY_REPORT_PACKET_DONE, "");
    }
    catch(const std::exception &error) {
        terminal(OB_QUALITY_REPORT_PACKET_ERROR, error.what());
    }
    catch(...) {
        terminal(OB_QUALITY_REPORT_PACKET_ERROR, "Unknown quality report export error");
    }
}

}  // namespace libobsensor
