#include "OmniBlePropertyService.hpp"

namespace libobsensor {
namespace omnible_property {

// Out-of-class definitions keep these C++11 constexpr members link-safe when
// a caller takes their address or otherwise odr-uses them.
constexpr uint32_t OmniBlePropertyService::kRecordingActionProperty;
constexpr uint32_t OmniBlePropertyService::kRecordingDirectoryProperty;
constexpr uint32_t OmniBlePropertyService::kRecordingFileNameProperty;

bool OmniBlePropertyService::buildRecordingDirectoryPayload(const char *directory, std::vector<uint8_t> *payload, std::string *error) {
    if(directory == nullptr) {
        if(error)
            *error = "Recording directory must not be null.";
        return false;
    }
    return buildTextPayload(directory, true, payload, error);
}

bool OmniBlePropertyService::buildRecordingFileNamePayload(const char *fileName, std::vector<uint8_t> *payload, std::string *error) {
    if(fileName == nullptr) {
        if(error)
            *error = "Recording file name must not be null.";
        return false;
    }
    return buildTextPayload(fileName, false, payload, error);
}

}  // namespace omnible_property
}  // namespace libobsensor
