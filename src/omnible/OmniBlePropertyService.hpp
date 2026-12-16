#pragma once

#include "libobsensor/h/Property.h"
#include "OmniBlePropertyProtocol.hpp"

namespace libobsensor {
namespace omnible_property {

class OmniBlePropertyService {
public:
    // Device-specific property IDs belong to the business service, not the
    // shared hardware protocol layer.
    static constexpr uint32_t kRecordingActionProperty    = OB_PROP_RECORDING_ACTION_INT;
    static constexpr uint32_t kRecordingDirectoryProperty = OB_STRUCT_FW_RECORDING_DIRECTORY;
    static constexpr uint32_t kRecordingFileNameProperty  = OB_STRUCT_FW_RECORDING_FILE_NAME;

    static bool buildRecordingDirectoryPayload(const char *directory, std::vector<uint8_t> *payload, std::string *error);

    static bool buildRecordingFileNamePayload(const char *fileName, std::vector<uint8_t> *payload, std::string *error);
};

}  // namespace omnible_property
}  // namespace libobsensor
