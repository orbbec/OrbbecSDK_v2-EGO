// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "EGODepthPresetEngine.hpp"
#include "IDepthWorkModeManager.hpp"
#include "preset/CompareHandler.hpp"
#include "preset/PropertyConfigHandler.hpp"
#include "preset/PresetHandler.hpp"
#include "preset/PostProcessingFilterHandler.hpp"
#include "preset/PresetDefinitions.hpp"
#include "environment/Version.hpp"

#include <iosfwd>
#include <string>

namespace libobsensor {

EGODepthPresetEngineV1::EGODepthPresetEngineV1(IDevice *owner) : PresetEngineBase(owner) {}

void EGODepthPresetEngineV1::init() {
    if(initialized_) {
        return;
    }

    // depth
    configEngine_.addLeaf("depth_alg_mode", std::make_shared<DepthWorkModeHandler>(owner_));
    configEngine_.addLeaf("laser_state", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_LASER_CONTROL_INT));
    configEngine_.addLeaf("laser_power_level", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_LASER_POWER_LEVEL_CONTROL_INT));
    configEngine_.addLeaf("depth_auto_exposure", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_DEPTH_AUTO_EXPOSURE_BOOL));
    configEngine_.addLeaf("depth_exposure_time", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_IR_EXPOSURE_INT));
    configEngine_.addLeaf("depth_gain", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_IR_GAIN_INT));
    configEngine_.addLeaf("target_mean_intensity", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_IR_BRIGHTNESS_INT));
    // rgb
    configEngine_.addLeaf("color_auto_exposure", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_COLOR_AUTO_EXPOSURE_BOOL));
    configEngine_.addLeaf("color_exposure_time", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_EXPOSURE_INT));
    configEngine_.addLeaf("color_auto_white_balance", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_COLOR_AUTO_WHITE_BALANCE_BOOL));
    configEngine_.addLeaf("color_white_balance", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_WHITE_BALANCE_INT));
    configEngine_.addLeaf("color_gain", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_GAIN_INT));
    configEngine_.addLeaf("color_contrast", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_CONTRAST_INT));
    configEngine_.addLeaf("color_saturation", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_SATURATION_INT));
    configEngine_.addLeaf("color_sharpness", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_SHARPNESS_INT));
    configEngine_.addLeaf("color_brightness", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_BRIGHTNESS_INT));
    configEngine_.addLeaf("color_hue", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_HUE_INT));
    configEngine_.addLeaf("color_gamma", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_GAMMA_INT));
    configEngine_.addLeaf("color_backlight_compensation", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_BACKLIGHT_COMPENSATION_INT));
    configEngine_.addLeaf("color_power_line_frequency", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_POWER_LINE_FREQUENCY_INT));

    initialized_.store(true);
}

EGODepthPresetEngine::EGODepthPresetEngine(IDevice *owner, uint32_t presetVersion) : PresetEngineBase(owner), presetVersion_(presetVersion) {}

void EGODepthPresetEngine::init() {
    if(initialized_) {
        return;
    }

    auto firmwareVersionInt = owner_->getFirmwareVersionInt();
    auto propServer         = owner_->getPropertyServer();
    const auto supportsReadWrite = [&](uint32_t propertyId) {
        return propServer && propServer->isPropertySupported(propertyId, PROP_OP_READ_WRITE, PROP_ACCESS_INTERNAL);
    };
    const bool softwareNoiseRemovalSupported = supportsReadWrite(OB_PROP_DEPTH_NOISE_REMOVAL_FILTER_BOOL)
                                               && supportsReadWrite(OB_PROP_DEPTH_NOISE_REMOVAL_FILTER_MAX_DIFF_INT)
                                               && supportsReadWrite(OB_PROP_DEPTH_NOISE_REMOVAL_FILTER_MAX_SPECKLE_SIZE_INT);
    const bool hardwareNoiseRemovalSupported = supportsReadWrite(OB_PROP_HW_NOISE_REMOVE_FILTER_ENABLE_BOOL)
                                               && supportsReadWrite(OB_PROP_HW_NOISE_REMOVE_FILTER_THRESHOLD_FLOAT);
    const bool frameInterleaveSupported = owner_->isComponentExists(OB_DEV_COMPONENT_FRAME_INTERLEAVE_MANAGER)
                                          && supportsReadWrite(OB_PROP_FRAME_INTERLEAVE_ENABLE_BOOL)
                                          && supportsReadWrite(OB_PROP_FRAME_INTERLEAVE_CONFIG_INDEX_INT);
    const bool disparityToDepthSupported = supportsReadWrite(OB_PROP_DISPARITY_TO_DEPTH_BOOL)
                                           && supportsReadWrite(OB_PROP_SDK_DISPARITY_TO_DEPTH_BOOL);

    // Factory Calib exposes the IR sensors instead of depth. Preset snapshots are
    // taken before switching modes, so exposure/ROI handlers must use a sensor
    // from the current mode for stream-state queries and deferred writes.
    const auto depthExposureSensor = owner_->isSensorExists(OB_SENSOR_DEPTH) ? OB_SENSOR_DEPTH : OB_SENSOR_IR_LEFT;

    // comment
    configEngine_.addLeaf("comment", std::make_shared<CommentHandler>("null means the device doesn't support this property and will ignore it"));
    // version
    configEngine_.declareObject(
        kApiVersion,
        [&](jsonmodel::ConfigEngine &engine) {
            engine.addLeaf("preset", std::make_shared<ValueCompareHandler<unsigned int>>(presetVersion_, CompareMode::Equal), true);
            engine.addLeaf("sdk", std::make_shared<VersionHandler>(OB_LIB_VERSION_STR, CompareMode::Ignore));
        },
        true);
    // device info
    configEngine_.declareObject(
        "device_info",
        [&](jsonmodel::ConfigEngine &engine) {
            auto devInfo = owner_->getInfo();
            engine.addLeaf(
                "comment",
                std::make_shared<CommentHandler>(
                    "extra vid/pid may be added to 'compatible_devices' to share this preset across devices; ensure their properties are compatible"));
            engine.addLeaf("fw_version", std::make_shared<VersionHandler>(devInfo->fwVersion_, CompareMode::Ignore));
            engine.addLeaf("compatible_devices", std::make_shared<CompatibleDevicesHandler>(devInfo->vid_, devInfo->pid_, 4), true);
            engine.addLeaf("name", std::make_shared<VersionHandler>(devInfo->fullName_, CompareMode::Ignore));
        },
        true);
    // parameters (required fields are marked required=true; unmarked fields default to optional and skip when missing, atomic groups all-or-nothing)
    configEngine_.declareObject(
        "parameters",
        [&](jsonmodel::ConfigEngine &engine) {
            engine.addLeaf(
                "comment",
                std::make_shared<CommentHandler>(
                    "all fields are optional; atomic groups (e.g. 'depth_ae_roi') are optional as a whole but require all child fields when present"));
            // device settings
            engine.declareObject("device", [&](jsonmodel::ConfigEngine &engine) {
                engine.addLeaf("device_ptp_clock_sync", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_DEVICE_PTP_CLOCK_SYNC_ENABLE_BOOL));
                engine.addLeaf("device_heartbeat", std::make_shared<HeartbeatHandler>(owner_, false));
                engine.addLeaf("device_firmware_log", std::make_shared<HeartbeatHandler>(owner_, true));
                engine.addLeaf("device_usb2_repeat_identify", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_DEVICE_USB2_REPEAT_IDENTIFY_BOOL));
            });
            // depth
            engine.declareObject(
                "sensor_depth",
                [&](jsonmodel::ConfigEngine &engine) {
                    if(presetVersion_ >= 3) {
                        engine.addObject(
                            "depth_preset",
                            [&](jsonmodel::ConfigEngine &engine) {
                                engine.addLeaf("name", nullptr);
                                engine.addLeaf("version", nullptr);
                            },
                            std::make_shared<DepthWorkModeV2Handler>(owner_));
                    }
                    else {
                        engine.addLeaf("depth_preset", std::make_shared<DepthWorkModeHandler>(owner_));
                    }
                    engine.addLeaf("depth_auto_exposure_priority",
                                   std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_DEPTH_AUTO_EXPOSURE_PRIORITY_INT));
                    engine.addLeaf("depth_auto_exposure", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_DEPTH_AUTO_EXPOSURE_BOOL));
                    engine.addLeaf("depth_ae_max_exposure",
                                   std::make_shared<DeferredPropertyConfigHandler<int>>(owner_, OB_PROP_IR_AE_MAX_EXPOSURE_INT, depthExposureSensor));
                    engine.addLeaf("mean_intensity_set_point", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_IR_BRIGHTNESS_INT));
                    engine.addLeaf("depth_exposure_time", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_IR_EXPOSURE_INT));
                    engine.addLeaf("depth_gain", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_IR_GAIN_INT));
                    engine.addLeaf("depth_unit", std::make_shared<PropertyConfigHandler<float>>(owner_, OB_PROP_DEPTH_UNIT_FLEXIBLE_ADJUSTMENT_FLOAT));
                    engine.addLeaf("laser_state", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_LASER_CONTROL_INT));
                    engine.addLeaf("laser_power_level", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_LASER_POWER_LEVEL_CONTROL_INT));
                    engine.addLeaf("laser_ranging_module", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_LDP_BOOL));
                    // depth ae_roi (atomic group: optional as a whole, but all corners required when present)
                    engine.addObject(
                        "depth_ae_roi",
                        [&](jsonmodel::ConfigEngine &engine) {
                            // all leaf configs handled by parent object
                            engine.declareLeaf(kLeftKey, true);    // int
                            engine.declareLeaf(kRightKey, true);   // int
                            engine.declareLeaf(kTopKey, true);     // int
                            engine.declareLeaf(kBottomKey, true);  // int
                        },
                        std::make_shared<RoiHandler>(owner_, OB_STRUCT_DEPTH_AE_ROI, depthExposureSensor));
                    // Factory Calib does not expose the frame-interleave component or D2D
                    // properties. Only register these optional sections when the complete
                    // capability exists; fetchPreset() exports the current mode immediately
                    // after the device is recreated.
                    if(frameInterleaveSupported) {
                        engine.addObject(
                            "frame_interleave",
                            [&](jsonmodel::ConfigEngine &engine) {
                                engine.declareLeaf(kEnableKey, true);                // bool
                                engine.declareLeaf(kInterleaveModeKey, true);        // string
                                engine.declareLeaf(kInterleaveConfigIndexKey, true); // int
                                engine.declareLeaf(kInterleaveParmas, true);         // array
                            },
                            std::make_shared<FrameInterleaveHandler>(owner_));
                    }
                    if(disparityToDepthSupported) {
                        engine.addLeaf("disparity_to_depth_mode", std::make_shared<D2DHandler>(owner_));
                    }
                    // disparity search (atomic group: optional as a whole, but inner fields required when present)
                    engine.addObject(
                        "disparity_search",
                        [&](jsonmodel::ConfigEngine &engine) {
                            engine.declareLeaf(kDisparitySearchRangeModeKey, true);  // int
                            engine.declareLeaf(kDisparitySearchOffsetKey, true);     // int
                        },
                        std::make_shared<DisparitySearchHandler>(owner_));
                    // Noise-removal settings are optional device capabilities. Register only complete
                    // read/write groups so preset export/import never touches unsupported properties.
                    if(hardwareNoiseRemovalSupported || softwareNoiseRemovalSupported) {
                        engine.declareObject("noise_removal_filter", [&](jsonmodel::ConfigEngine &engine) {
                            if(hardwareNoiseRemovalSupported) {
                                engine.addObject(
                                    "hardware",
                                    [&](jsonmodel::ConfigEngine &engine) {
                                        engine.declareLeaf(kEnableKey, true);                       // bool
                                        engine.declareLeaf(kNoiseRemovalFilterThresholdKey, true);  // float
                                    },
                                    std::make_shared<HardwareNoiseRemovalFilterHandler>(owner_));
                            }
                            if(softwareNoiseRemovalSupported) {
                                engine.addObject(
                                    "software",
                                    [&](jsonmodel::ConfigEngine &engine) {
                                        engine.declareLeaf(kEnableKey, true);                           // bool
                                        engine.declareLeaf(kNoiseRemovalFilterMinDifferenceKey, true);  // int
                                        engine.declareLeaf(kNoiseRemovalFilterMaxSizeKey, true);        // int
                                    },
                                    std::make_shared<SoftwareNoiseRemovalFilterHandler>(owner_));
                            }
                        });
                    }
                    // Post processing filter
                    engine.addLeaf("post_processing_filter", std::make_shared<PostProcessingFilterHandler>(owner_, OB_SENSOR_DEPTH));
                    // image orientation
                    engine.declareObject("image_orientation", [&](jsonmodel::ConfigEngine &engine) {
                        engine.addLeaf("flip", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_DEPTH_FLIP_BOOL));
                        engine.addLeaf("mirror", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_DEPTH_MIRROR_BOOL));
                        engine.addLeaf("rotation", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_DEPTH_ROTATE_INT));
                    });
                },
                true);
            // color
            engine.declareObject("sensor_color", [&](jsonmodel::ConfigEngine &engine) {
                engine.addLeaf("color_auto_exposure_priority", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_AUTO_EXPOSURE_PRIORITY_INT));
                engine.addLeaf("color_auto_exposure", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_COLOR_AUTO_EXPOSURE_BOOL));
                engine.addLeaf("color_denoising_level", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_DENOISING_LEVEL_INT));
                engine.addLeaf("color_ae_max_exposure",
                               std::make_shared<DeferredPropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_AE_MAX_EXPOSURE_INT, OB_SENSOR_COLOR));
                engine.addLeaf("color_exposure_time", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_EXPOSURE_INT));
                engine.addLeaf("color_gain", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_GAIN_INT));
                engine.addLeaf("color_brightness", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_BRIGHTNESS_INT));
                engine.addLeaf("color_auto_white_balance", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_COLOR_AUTO_WHITE_BALANCE_BOOL));
                engine.addLeaf("color_white_balance", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_WHITE_BALANCE_INT));
                engine.addLeaf("color_sharpness", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_SHARPNESS_INT));
                engine.addLeaf("color_gamma", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_GAMMA_INT));
                engine.addLeaf("color_hue", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_HUE_INT));
                engine.addLeaf("color_backlight_compensation", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_BACKLIGHT_COMPENSATION_INT));
                engine.addLeaf("color_contrast", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_CONTRAST_INT));
                engine.addLeaf("color_saturation", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_SATURATION_INT));
                engine.addLeaf("color_power_line_frequency", std::make_shared<ColorPowerLineFrequencyHandler>(owner_));
                engine.addLeaf("color_anti_flicker", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_COLOR_ANTI_FLICKER_BOOL));
                engine.addLeaf("mjpeg_quality", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_MJPEG_QUALITY_INT));
                engine.addLeaf("color_preset", std::make_shared<ColorPresetHandler>(owner_, firmwareVersionInt >= 10736));
                // ae_roi (atomic group: optional as a whole, but all corners required when present)
                engine.addObject(
                    "color_ae_roi",
                    [&](jsonmodel::ConfigEngine &engine) {
                        // all leaf configs handled by parent object
                        engine.declareLeaf(kLeftKey, true);    // int
                        engine.declareLeaf(kRightKey, true);   // int
                        engine.declareLeaf(kTopKey, true);     // int
                        engine.declareLeaf(kBottomKey, true);  // int
                    },
                    std::make_shared<RoiHandler>(owner_, OB_STRUCT_COLOR_AE_ROI, OB_SENSOR_COLOR));
                // image orientation
                engine.declareObject("image_orientation", [&](jsonmodel::ConfigEngine &engine) {
                    engine.addLeaf("flip", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_COLOR_FLIP_BOOL));
                    engine.addLeaf("mirror", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_COLOR_MIRROR_BOOL));
                    engine.addLeaf("rotation", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_COLOR_ROTATE_INT));
                });
                // Post processing filter
                engine.addLeaf("post_processing_filter", std::make_shared<PostProcessingFilterHandler>(owner_, OB_SENSOR_COLOR));
            });
            // left ir
            engine.declareObject("sensor_left_ir", [&](jsonmodel::ConfigEngine &engine) {
                // image orientation
                engine.declareObject("image_orientation", [&](jsonmodel::ConfigEngine &engine) {
                    engine.addLeaf("flip", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_IR_FLIP_BOOL));
                    engine.addLeaf("mirror", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_IR_MIRROR_BOOL));
                    engine.addLeaf("rotation", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_IR_ROTATE_INT));
                });
                // Post processing filter
                engine.addLeaf("post_processing_filter", std::make_shared<PostProcessingFilterHandler>(owner_, OB_SENSOR_IR_LEFT));
            });
            // right ir
            engine.declareObject("sensor_right_ir", [&](jsonmodel::ConfigEngine &engine) {
                // image orientation
                engine.declareObject("image_orientation", [&](jsonmodel::ConfigEngine &engine) {
                    engine.addLeaf("flip", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_IR_RIGHT_FLIP_BOOL));
                    engine.addLeaf("mirror", std::make_shared<PropertyConfigHandler<bool>>(owner_, OB_PROP_IR_RIGHT_MIRROR_BOOL));
                    engine.addLeaf("rotation", std::make_shared<PropertyConfigHandler<int>>(owner_, OB_PROP_IR_RIGHT_ROTATE_INT));
                });
                // Post processing filter
                engine.addLeaf("post_processing_filter", std::make_shared<PostProcessingFilterHandler>(owner_, OB_SENSOR_IR_RIGHT));
            });
        },
        true);

    initialized_.store(true);
}

}  // namespace libobsensor
