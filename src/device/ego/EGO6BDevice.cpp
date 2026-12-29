// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "EGO6BDevice.hpp"

#include "EGO6BImuCapability.hpp"
#include "DataAcquisitionAlgParamManager.hpp"

#include "EGODepthDepthWorkModeManager.hpp"
#include "EGOStreamDemuxer.hpp"
#include "EGOStreamStrategy.hpp"
#include "EGOVideoSensor.hpp"
#include "SourcePortInfo.hpp"
#include "audio/IAudioChannelCountConfigurable.hpp"
#include "common/DevicePids.hpp"
#include "common/DeviceSeriesInfo.hpp"
#include "component/fwlog/FirmwareLogManager.hpp"
#include "component/custommetadata/CustomMetadataManager.hpp"
#include "component/fwrecord/FwRecordProfileManager.hpp"
#include "component/fwrecord/FwRecordingDirectoryManager.hpp"
#include "component/fwrecord/RecordingSessionResultManager.hpp"
#include "component/httpfileservice/SdcardMultipartUploadPort.hpp"
#include "component/timezone/HostTimeInfoManager.hpp"
#include "component/usbfileservice/UsbFileServiceManager.hpp"
#include "environment/EnvConfig.hpp"
#include "firmwareupdater/FirmwareUpdater.hpp"
#include "frame/Frame.hpp"
#include "hid/DirectionKeyService.hpp"
#include "hid/BatteryInfoService.hpp"
#include "hid/EgoStateService.hpp"
#include "hid/SharedDataStreamPort.hpp"
#include "monitor/DeviceMonitor.hpp"
#include "property/CommonPropertyAccessors.hpp"
#include "property/PropertyServer.hpp"
#include "property/UvcPropertyAccessor.hpp"
#include "property/VendorPropertyAccessor.hpp"
#include "sensor/audio/AudioSensor.hpp"
#include "sensor/imu/AccelSensor.hpp"
#include "sensor/imu/GyroSensor.hpp"
#include "sensor/imu/ImuStreamer.hpp"
#include "sensor/imu/MagSensor.hpp"
#include "sensor/imu/MagStreamer.hpp"
#include "sensor/video/VideoSensor.hpp"
#include "stream/StreamProfileFactory.hpp"
#include "timestamp/DeviceClockSynchronizer.hpp"
#include "syncconfig/DeviceSyncConfigurator.hpp"
#include "timestamp/FrameTimestampCalculator.hpp"
#include "timestamp/GlobalTimestampFitter.hpp"
#include "usb/uvc/UvcDevicePort.hpp"
#include "utils/PublicTypeHelper.hpp"
#include "utils/Utils.hpp"

#include <algorithm>
#include <atomic>
#include <tuple>
#include <utility>
#include <vector>

namespace libobsensor {

namespace {
constexpr uint16_t EGO6B_USB_MAX_CMD_DATA_SIZE = 232;

// The firmware switches this Y16 endpoint between depth and raw disparity.
class EGO6BDepthSensor : public VideoSensor {
public:
    EGO6BDepthSensor(IDevice *owner, const std::shared_ptr<ISourcePort> &backend) : VideoSensor(owner, OB_SENSOR_DEPTH, backend) {}

    void markOutputDisparityFrame(bool enable) {
        outputDisparityFrame_.store(enable, std::memory_order_relaxed);
    }

protected:
    void outputFrame(std::shared_ptr<Frame> frame) override {
        auto videoFrame = frame->as<VideoFrame>();
        videoFrame->setPixelType(outputDisparityFrame_.load(std::memory_order_relaxed) ? OB_PIXEL_DISPARITY : OB_PIXEL_DEPTH);
        VideoSensor::outputFrame(std::move(frame));
    }

private:
    std::atomic_bool outputDisparityFrame_{ false };
};

std::shared_ptr<const StreamProfile> normalizeH265AliasProfile(const std::shared_ptr<const StreamProfile> &profile) {
    return profile && profile->getFormat() == OB_FORMAT_HEVC ? profile->clone(OB_FORMAT_H265) : profile;
}

std::vector<std::shared_ptr<const SourcePortInfo>> getSortedUvcPorts(const SourcePortInfoList &ports) {
    std::vector<std::shared_ptr<const SourcePortInfo>> uvcPorts;
    for(const auto &port: ports) {
        if(port->portType == SOURCE_PORT_USB_UVC) {
            uvcPorts.push_back(port);
        }
    }
    std::sort(uvcPorts.begin(), uvcPorts.end(), [](const std::shared_ptr<const SourcePortInfo> &lhs,
                                                    const std::shared_ptr<const SourcePortInfo> &rhs) {
        auto left  = std::dynamic_pointer_cast<const USBSourcePortInfo>(lhs);
        auto right = std::dynamic_pointer_cast<const USBSourcePortInfo>(rhs);
        return left && right && left->infIndex < right->infIndex;
    });
    return uvcPorts;
}
}  // namespace

EGO6BDevice::EGO6BDevice(const std::shared_ptr<const IDeviceEnumInfo> &info) : DeviceBase(info) {
    init();
    checkAndStartHeartbeat();
}

EGO6BDevice::~EGO6BDevice() noexcept = default;

void EGO6BDevice::init() {
    initSensorList();
    initProperties();

    // Temporarily disable EGO6B depth work mode support.
    // registerComponent(OB_DEV_COMPONENT_DEPTH_WORK_MODE_MANAGER, std::make_shared<EGODepthDepthWorkModeManager>(this));
    fetchDeviceInfo();
    fetchExtensionInfo();
    registerComponent(OB_DEV_COMPONENT_ALG_PARAM_MANAGER, std::make_shared<DataAcquisitionAlgParamManager>(this));

    // EGO6B uses the same USB SD-card file service and multipart-upload protocol as EGO Pro.
    {
        auto vendorAccessor = getComponentT<VendorPropertyAccessor>(OB_DEV_COMPONENT_MAIN_PROPERTY_ACCESSOR, false);
        if(vendorAccessor) {
            auto vendorAccessorSharedPtr = vendorAccessor.get();
            registerComponent(OB_DEV_COMPONENT_SDCARD_FILE_SERVICE_MANAGER, [this, vendorAccessorSharedPtr]() {
                return std::make_shared<UsbFileServiceManager>(this, vendorAccessorSharedPtr, true);
            });
            registerComponent(OB_DEV_COMPONENT_SDCARD_MULTIPART_UPLOAD, [this, vendorAccessorSharedPtr]() {
                return std::make_shared<SdcardMultipartUploadPort>(this, vendorAccessorSharedPtr);
            });
        }
    }

    registerComponent(OB_DEV_COMPONENT_DEVICE_CLOCK_SYNCHRONIZER,
                      std::make_shared<DeviceClockSynchronizer>(this, deviceTimeFreq_, deviceTimeFreq_));
    registerComponent(OB_DEV_COMPONENT_FW_RECORD_PROFILE_MANAGER, [this]() { return std::make_shared<FwRecordProfileManager>(this); });
    registerComponent(OB_DEV_COMPONENT_SENSOR_STREAM_STRATEGY, [this]() { return std::make_shared<EGOStreamStrategy>(this); });
    registerComponent(OB_DEV_COMPONENT_FIRMWARE_UPDATER, [this]() {
        std::shared_ptr<FirmwareUpdater> firmwareUpdater;
        TRY_EXECUTE({ firmwareUpdater = std::make_shared<FirmwareUpdater>(this); })
        return firmwareUpdater;
    });

    auto hostTimeInfoManager = std::make_shared<HostTimeInfoManager>(this);
    registerComponent(OB_DEV_COMPONENT_HOST_TIME_INFO_MANAGER, hostTimeInfoManager);
    BEGIN_TRY_EXECUTE({ hostTimeInfoManager->setHostTimeInfoToDevice(); })
    CATCH_EXCEPTION_AND_EXECUTE({ LOG_WARN("Failed to initialize host time information for EGO6B device"); })

    auto globalTimestampFilter = std::make_shared<GlobalTimestampFitter>(this, deviceTimeFreq_);
    registerComponent(OB_DEV_COMPONENT_GLOBAL_TIMESTAMP_FILTER, globalTimestampFilter);

    auto propertyServer = getPropertyServer();
    auto vendorAccessor = getComponentT<VendorPropertyAccessor>(OB_DEV_COMPONENT_MAIN_PROPERTY_ACCESSOR);
    propertyServer->registerProperty(OB_STRUCT_DEVICE_MODEL_TYPE, "r", "r", vendorAccessor.get());
    propertyServer->registerProperty(OB_STRUCT_EGO_STATE_REPORT, "r", "r", vendorAccessor.get());
    propertyServer->registerProperty(OB_STRUCT_RECORDING_SESSION_RESULT, "", "rw", vendorAccessor.get());
    registerComponent(OB_DEV_COMPONENT_RECORDING_SESSION_RESULT_MANAGER,
                      std::make_shared<RecordingSessionResultManager>(this, vendorAccessor.get()));
}

void EGO6BDevice::initSensorStreamProfile(const std::shared_ptr<ISensor> &sensor) {
    const auto sensorType = sensor->getSensorType();
    auto profile          = StreamProfileFactory::getDefaultStreamProfileFromEnvConfig(deviceInfo_->name_, sensorType);
    if(profile) {
        sensor->updateDefaultStreamProfile(normalizeH265AliasProfile(profile));
    }

    if(sensor->getSensorType() != OB_SENSOR_AUDIO) {
        auto algParamManager = getComponentT<DataAcquisitionAlgParamManager>(OB_DEV_COMPONENT_ALG_PARAM_MANAGER, false);
        if(algParamManager) {
            algParamManager->bindStreamProfileParams(sensor->getStreamProfileList());
        }
    }
}

void EGO6BDevice::initSensorList() {
    registerComponent(OB_DEV_COMPONENT_FRAME_PROCESSOR_FACTORY, [this]() {
        std::shared_ptr<FrameProcessorFactory> factory;
        TRY_EXECUTE({ factory = std::make_shared<FrameProcessorFactory>(this); })
        return factory;
    });

    const auto &ports    = enumInfo_->getSourcePortInfoList();
    const auto  uvcPorts = getSortedUvcPorts(ports);

    // Sorted UVC functions: UVC1 is the four-camera fisheye Color group,
    // UVC2 is Depth, and UVC3 is the two-camera MX6800 front Color group.
    if(uvcPorts.size() >= 3) {
        const auto colorGroupPort = uvcPorts[0];
        const auto depthPort      = uvcPorts[1];
        const auto frontColorPort = uvcPorts[2];

        registerComponent(OB_DEV_COMPONENT_EGO6B_COLOR_DEMUXER, [this, colorGroupPort]() {
            auto port      = getSourcePort(colorGroupPort);
            auto videoPort = std::dynamic_pointer_cast<IVideoStreamPort>(port);
            EGODemuxConfig config;
            config.camIdToFrameType = {
                { static_cast<uint8_t>(2), OB_FRAME_COLOR_RIGHT },
                { static_cast<uint8_t>(3), OB_FRAME_COLOR_RIGHT_EYE },
                { static_cast<uint8_t>(4), OB_FRAME_COLOR_LEFT_EYE },
                { static_cast<uint8_t>(5), OB_FRAME_COLOR_LEFT },
            };
            config.stopStreamPropertyId = OB_PROP_STOP_COLOR_RIGHT_STREAM_BOOL;
            return std::make_shared<EGOStreamDemuxer>(this, videoPort, config);
        });

        registerComponent(OB_DEV_COMPONENT_EGO6B_FRONT_COLOR_DEMUXER, [this, frontColorPort]() {
            auto port      = getSourcePort(frontColorPort);
            auto videoPort = std::dynamic_pointer_cast<IVideoStreamPort>(port);
            EGODemuxConfig config;
            config.camIdToFrameType = {
                { static_cast<uint8_t>(0), OB_FRAME_COLOR_LEFT_FRONT },
                { static_cast<uint8_t>(1), OB_FRAME_COLOR_RIGHT_FRONT },
            };
            config.stopStreamPropertyId = OB_PROP_STOP_COLOR_RIGHT_STREAM_BOOL;
            return std::make_shared<EGOStreamDemuxer>(this, videoPort, config);
        });

        const auto registerColorGroup = [this](const std::shared_ptr<const SourcePortInfo> &physicalPort, DeviceComponentId demuxerComponent,
                                               const std::vector<std::tuple<OBSensorType, DeviceComponentId, DeviceComponentId, uint8_t>> &channels) {
            for(const auto &channel: channels) {
                const OBSensorType     sensorType          = std::get<0>(channel);
                const DeviceComponentId sensorComponent   = std::get<1>(channel);
                const DeviceComponentId processorComponent = std::get<2>(channel);
                const uint8_t          camId               = std::get<3>(channel);
                registerComponent(sensorComponent, [this, sensorType, processorComponent, demuxerComponent, camId]() {
                    auto demuxer = getComponentT<EGOStreamDemuxer>(demuxerComponent);
                    auto sensor  = std::make_shared<EGOVideoSensor>(this, sensorType, demuxer->createVirtualPort(camId), OB_PROP_STOP_COLOR_STREAM_BOOL);
                    sensor->enableTimestampAnomalyDetection(false);
                    sensor->updateFormatFilterConfig({ { FormatFilterPolicy::REPLACE, OB_FORMAT_HEVC, OB_FORMAT_H265, nullptr },
                                                       { FormatFilterPolicy::REMOVE, OB_FORMAT_BGR, OB_FORMAT_ANY, nullptr },
                                                       { FormatFilterPolicy::REMOVE, OB_FORMAT_BGRA, OB_FORMAT_ANY, nullptr } });
                    sensor->setFrameTimestampCalculator(std::make_shared<FrameTimestampCalculatorOverUvcSCR>(this, frameTimeFreq_));
                    sensor->setGlobalTimestampCalculator(std::make_shared<GlobalTimestampCalculator>(this, deviceTimeFreq_, frameTimeFreq_));
                    if(auto processor = getComponentT<FrameProcessor>(processorComponent, false)) {
                        sensor->setFrameProcessor(processor.get());
                    }
                    initSensorStreamProfile(sensor);
                    return sensor;
                }, true);
                registerSensorPortInfo(sensorType, physicalPort);
                registerComponent(processorComponent, [this, sensorType]() {
                    return getComponentT<FrameProcessorFactory>(OB_DEV_COMPONENT_FRAME_PROCESSOR_FACTORY)->createFrameProcessor(sensorType);
                });
            }
        };

        registerColorGroup(colorGroupPort, OB_DEV_COMPONENT_EGO6B_COLOR_DEMUXER, {
            std::make_tuple(OB_SENSOR_COLOR_RIGHT, OB_DEV_COMPONENT_RIGHT_COLOR_SENSOR, OB_DEV_COMPONENT_RIGHT_COLOR_FRAME_PROCESSOR, static_cast<uint8_t>(2)),
            std::make_tuple(OB_SENSOR_COLOR_RIGHT_EYE, OB_DEV_COMPONENT_RIGHT_EYE_COLOR_SENSOR, OB_DEV_COMPONENT_RIGHT_EYE_COLOR_FRAME_PROCESSOR,
                            static_cast<uint8_t>(3)),
            std::make_tuple(OB_SENSOR_COLOR_LEFT_EYE, OB_DEV_COMPONENT_LEFT_EYE_COLOR_SENSOR, OB_DEV_COMPONENT_LEFT_EYE_COLOR_FRAME_PROCESSOR,
                            static_cast<uint8_t>(4)),
            std::make_tuple(OB_SENSOR_COLOR_LEFT, OB_DEV_COMPONENT_LEFT_COLOR_SENSOR, OB_DEV_COMPONENT_LEFT_COLOR_FRAME_PROCESSOR, static_cast<uint8_t>(5)),
        });

        registerColorGroup(frontColorPort, OB_DEV_COMPONENT_EGO6B_FRONT_COLOR_DEMUXER, {
            std::make_tuple(OB_SENSOR_COLOR_LEFT_FRONT, OB_DEV_COMPONENT_LEFT_FRONT_COLOR_SENSOR, OB_DEV_COMPONENT_LEFT_FRONT_COLOR_FRAME_PROCESSOR,
                            static_cast<uint8_t>(0)),
            std::make_tuple(OB_SENSOR_COLOR_RIGHT_FRONT, OB_DEV_COMPONENT_RIGHT_FRONT_COLOR_SENSOR, OB_DEV_COMPONENT_RIGHT_FRONT_COLOR_FRAME_PROCESSOR,
                            static_cast<uint8_t>(1)),
        });

        registerComponent(OB_DEV_COMPONENT_MAIN_PROPERTY_ACCESSOR, [this, colorGroupPort]() {
            auto port = getSourcePort(colorGroupPort);
            if(auto uvcPort = std::dynamic_pointer_cast<UvcDevicePort>(port)) {
                uvcPort->updateXuUnit(OB_EGO_XU_UNIT);
            }
            auto accessor = std::make_shared<VendorPropertyAccessor>(this, port);
            accessor->setRawdataTransferPacketSize(EGO6B_USB_MAX_CMD_DATA_SIZE);
            accessor->setStructListDataTransferPacketSize(EGO6B_USB_MAX_CMD_DATA_SIZE);
            return accessor;
        });
        registerComponent(OB_DEV_COMPONENT_DEVICE_MONITOR, [this, colorGroupPort]() {
            auto port = getSourcePort(colorGroupPort);
            if(auto uvcPort = std::dynamic_pointer_cast<UvcDevicePort>(port)) {
                uvcPort->updateXuUnit(OB_EGO_XU_UNIT);
            }
            return std::make_shared<DeviceMonitor>(this, port);
        });

        registerComponent(
            OB_DEV_COMPONENT_DEPTH_SENSOR,
            [this, depthPort]() {
                auto sensor = std::make_shared<EGO6BDepthSensor>(this, getSourcePort(depthPort));
                sensor->enableTimestampAnomalyDetection(false);
                sensor->setFrameTimestampCalculator(std::make_shared<FrameTimestampCalculatorOverUvcSCR>(this, frameTimeFreq_));
                sensor->setGlobalTimestampCalculator(std::make_shared<GlobalTimestampCalculator>(this, deviceTimeFreq_, frameTimeFreq_));

                bool hardwareD2D = true;
                BEGIN_TRY_EXECUTE({ hardwareD2D = getPropertyServer()->getPropertyValueT<bool>(OB_PROP_DISPARITY_TO_DEPTH_BOOL); })
                CATCH_EXCEPTION_AND_EXECUTE({})
                sensor->markOutputDisparityFrame(!hardwareD2D);

                if(auto processor = getComponentT<FrameProcessor>(OB_DEV_COMPONENT_DEPTH_FRAME_PROCESSOR, false)) {
                    sensor->setFrameProcessor(processor.get());
                    OBPropertyValue value{};
                    value.intValue = hardwareD2D;
                    processor->setPropertyValue(OB_PROP_DISPARITY_TO_DEPTH_BOOL, value);
                }

                initSensorStreamProfile(sensor);
                return sensor;
            },
            true);
        registerSensorPortInfo(OB_SENSOR_DEPTH, depthPort);
        registerComponent(OB_DEV_COMPONENT_DEPTH_FRAME_PROCESSOR, [this]() {
            auto factory = getComponentT<FrameProcessorFactory>(OB_DEV_COMPONENT_FRAME_PROCESSOR_FACTORY);
            return factory->createFrameProcessor(OB_SENSOR_DEPTH);
        });
    }

    const auto audioIt = std::find_if(ports.begin(), ports.end(), [](const std::shared_ptr<const SourcePortInfo> &port) {
        return port->portType == SOURCE_PORT_USB_UAC;
    });
    if(audioIt != ports.end()) {
        const auto audioPort = *audioIt;
        registerComponent(OB_DEV_COMPONENT_AUDIO_SENSOR, [this, audioPort]() {
            auto port = getSourcePort(audioPort);
            if(auto configurable = std::dynamic_pointer_cast<IAudioChannelCountConfigurable>(port)) {
                configurable->setAudioChannelCount(1);
            }
            auto sensor = std::make_shared<AudioSensor>(this, port);
            sensor->enableTimestampAnomalyDetection(false);
            initSensorStreamProfile(sensor);
            return sensor;
        }, true);
        registerSensorPortInfo(OB_SENSOR_AUDIO, audioPort);
    }

    const auto imuIt = std::find_if(ports.begin(), ports.end(), [](const std::shared_ptr<const SourcePortInfo> &port) {
        return port->portType == SOURCE_PORT_USB_HID;
    });
    if(imuIt != ports.end()) {
        const auto imuPort = *imuIt;
        registerComponent(OB_DEV_COMPONENT_SHARED_HID_STREAM, [this, imuPort]() {
            return std::make_shared<SharedDataStreamPort>(this, std::dynamic_pointer_cast<IDataStreamPort>(getSourcePort(imuPort)));
        });
        registerComponent(OB_DEV_COMPONENT_IMU_STREAMER, [this]() {
            auto sharedPort = getComponentT<SharedDataStreamPort>(OB_DEV_COMPONENT_SHARED_HID_STREAM);
            return std::make_shared<ImuStreamer>(this, sharedPort->createClientPort(), std::vector<std::shared_ptr<IFilter>>{},
                                                 std::make_shared<HidImuSampleDecoder>(std::make_shared<ImuCalculatorBMI088>()), true);
        });
        registerComponent(OB_DEV_COMPONENT_DIRECTION_KEY_SERVICE, [this]() {
            return std::make_shared<DirectionKeyService>(this, getComponentT<SharedDataStreamPort>(OB_DEV_COMPONENT_SHARED_HID_STREAM)->createClientPort());
        });
        registerComponent(OB_DEV_COMPONENT_BATTERY_INFO_SERVICE, [this]() {
            return std::make_shared<BatteryInfoService>(this, getComponentT<SharedDataStreamPort>(OB_DEV_COMPONENT_SHARED_HID_STREAM)->createClientPort());
        });
        registerComponent(OB_DEV_COMPONENT_EGO_STATE_SERVICE, [this]() {
            return std::make_shared<EgoStateService>(this, getComponentT<SharedDataStreamPort>(OB_DEV_COMPONENT_SHARED_HID_STREAM)->createClientPort());
        });

        const auto pid          = enumInfo_->getPid();
        const auto imuCapability = getEGO6BImuCapability(pid);
        if(imuCapability.hasMagnetometer) {
            registerComponent(OB_DEV_COMPONENT_MAG_STREAMER, [this]() {
                auto sharedPort = getComponentT<SharedDataStreamPort>(OB_DEV_COMPONENT_SHARED_HID_STREAM);
                return std::make_shared<MagStreamer>(this, sharedPort->createClientPort());
            });
        }
        for(const auto &entry: imuCapability.sensors) {
            const auto type      = entry.sensorType;
            const auto component = entry.componentId;
            registerComponent(component, [this, imuPort, type]() {
                auto streamer = getComponentT<ImuStreamer>(OB_DEV_COMPONENT_IMU_STREAMER);
                auto port = getSourcePort(imuPort);
                std::shared_ptr<SensorBase> sensor;
                if(type == OB_SENSOR_ACCEL_LEFT || type == OB_SENSOR_ACCEL_RIGHT) {
                    sensor = std::make_shared<AccelSensor>(this, port, streamer.get(), true, type);
                }
                else {
                    sensor = std::make_shared<GyroSensor>(this, port, streamer.get(), true, type);
                }
                sensor->setGlobalTimestampCalculator(std::make_shared<GlobalTimestampCalculator>(this, deviceTimeFreq_, frameTimeFreq_));
                sensor->enableTimestampAnomalyDetection(false);
                initSensorStreamProfile(sensor);
                return sensor;
            }, true);
            registerSensorPortInfo(type, imuPort);
        }
        LOG_DEBUG("EGO6B IMU sensors registered for pid=0x{:04X}; shared HID IMU payload size={}", pid, sizeof(OBHidImuSample));

        if(imuCapability.hasMagnetometer) {
            registerComponent(OB_DEV_COMPONENT_MAG_SENSOR, [this, imuPort]() {
                auto streamer = getComponentT<MagStreamer>(OB_DEV_COMPONENT_MAG_STREAMER);
                auto sensor   = std::make_shared<MagSensor>(this, getSourcePort(imuPort), streamer.get(), true);
                sensor->enableTimestampAnomalyDetection(false);
                sensor->setFrameTimestampCalculator(std::make_shared<FrameTimestampCalculatorDirectly>(this, frameTimeFreq_));
                sensor->setGlobalTimestampCalculator(std::make_shared<GlobalTimestampCalculator>(this, deviceTimeFreq_, frameTimeFreq_));
                initSensorStreamProfile(sensor);
                return sensor;
            }, true);
            registerSensorPortInfo(OB_SENSOR_MAG, imuPort);
        }

    }
}

void EGO6BDevice::initProperties() {
    auto propertyServer = std::make_shared<PropertyServer>(this);
    const auto sensors  = getSensorTypeList();
    if(std::find(sensors.begin(), sensors.end(), OB_SENSOR_COLOR_LEFT) != sensors.end()) {
        auto uvcAccessor = std::make_shared<LazyPropertyAccessor>([this]() {
            return std::make_shared<UvcPropertyAccessor>(getSourcePort(getSensorPortInfo(OB_SENSOR_COLOR_LEFT)));
        });
        propertyServer->registerProperty(OB_PROP_COLOR_AUTO_EXPOSURE_BOOL, "rw", "rw", uvcAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_GAIN_INT, "rw", "rw", uvcAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_SATURATION_INT, "rw", "rw", uvcAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_AUTO_WHITE_BALANCE_BOOL, "rw", "rw", uvcAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_WHITE_BALANCE_INT, "rw", "rw", uvcAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_BRIGHTNESS_INT, "rw", "rw", uvcAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_SHARPNESS_INT, "rw", "rw", uvcAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_CONTRAST_INT, "rw", "rw", uvcAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_POWER_LINE_FREQUENCY_INT, "rw", "rw", uvcAccessor);

        auto vendorAccessor = std::make_shared<LazySuperPropertyAccessor>([this]() {
            return getComponentT<VendorPropertyAccessor>(OB_DEV_COMPONENT_MAIN_PROPERTY_ACCESSOR).get();
        });
        if(std::find(sensors.begin(), sensors.end(), OB_SENSOR_DEPTH) != sensors.end()) {
            auto depthUvcAccessor = std::make_shared<LazyPropertyAccessor>([this]() {
                return std::make_shared<UvcPropertyAccessor>(getSourcePort(getSensorPortInfo(OB_SENSOR_DEPTH)));
            });
            propertyServer->registerProperty(OB_PROP_STOP_DEPTH_STREAM_BOOL, "", "w", vendorAccessor);
            propertyServer->registerProperty(OB_PROP_DEPTH_AUTO_EXPOSURE_BOOL, "rw", "rw", vendorAccessor);
            propertyServer->registerProperty(OB_PROP_DEPTH_AUTO_EXPOSURE_PRIORITY_INT, "rw", "rw", vendorAccessor);
            propertyServer->registerProperty(OB_PROP_DEPTH_EXPOSURE_INT, "rw", "rw", vendorAccessor);
            propertyServer->registerProperty(OB_PROP_DEPTH_GAIN_INT, "rw", "rw", depthUvcAccessor);
            propertyServer->aliasProperty(OB_PROP_IR_AUTO_EXPOSURE_BOOL, OB_PROP_DEPTH_AUTO_EXPOSURE_BOOL);
            propertyServer->aliasProperty(OB_PROP_IR_EXPOSURE_INT, OB_PROP_DEPTH_EXPOSURE_INT);
            propertyServer->aliasProperty(OB_PROP_IR_GAIN_INT, OB_PROP_DEPTH_GAIN_INT);
            propertyServer->registerProperty(OB_PROP_DISPARITY_TO_DEPTH_BOOL, "rw", "rw", vendorAccessor);
            propertyServer->registerAccessCallback(
                OB_PROP_DISPARITY_TO_DEPTH_BOOL,
                [this](uint32_t, const uint8_t *data, size_t dataSize, PropertyOperationType operationType) {
                    if(operationType != PROP_OP_WRITE || !data || dataSize < sizeof(uint32_t)) {
                        return;
                    }
                    auto sensor = getComponentT<EGO6BDepthSensor>(OB_DEV_COMPONENT_DEPTH_SENSOR, false);
                    if(sensor) {
                        const bool hardwareD2D = *reinterpret_cast<const uint32_t *>(data) != 0;
                        sensor->markOutputDisparityFrame(!hardwareD2D);
                        if(auto processor = getComponentT<FrameProcessor>(OB_DEV_COMPONENT_DEPTH_FRAME_PROCESSOR, false)) {
                            OBPropertyValue value{};
                            value.intValue = hardwareD2D;
                            processor->setPropertyValue(OB_PROP_DISPARITY_TO_DEPTH_BOOL, value);
                        }
                    }
                });
        }
        propertyServer->registerProperty(OB_PROP_COLOR_EXPOSURE_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_ANTI_FLICKER_BOOL, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_VERSION, "", "r", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_HOST_TIME_INFO, "", "w", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_DEVICE_SERIAL_NUMBER, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_DEVICE_USER_NAME, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_DEVICE_TIME, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_GET_TF_CARD_CAPACITY, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_DEVICE_TEMPERATURE, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_REBOOT_DEVICE_BOOL, "w", "w", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_RECORDING_PROMPT_INT, "rw", "w", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_DEVICE_AUDIO_OUTPUT_VOLUME_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_BOOT_INTO_RECOVERY_MODE_BOOL, "w", "w", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_GYRO_ODR_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_ACCEL_ODR_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_GYRO_FULL_SCALE_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_ACCEL_FULL_SCALE_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_GET_ACCEL_PRESETS_ODR_LIST, "", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_GET_ACCEL_PRESETS_FULL_SCALE_LIST, "", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_GET_GYRO_PRESETS_ODR_LIST, "", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_GET_GYRO_PRESETS_FULL_SCALE_LIST, "", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_ACCEL_SWITCH_BOOL, "", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_GYRO_SWITCH_BOOL, "", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_MAG_ODR_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_MAG_FULL_SCALE_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_GET_MAG_PRESETS_ODR_LIST, "", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_GET_MAG_PRESETS_FULL_SCALE_LIST, "", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_MAG_SWITCH_BOOL, "", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_DEPTH_CALIB_PARAM, "", "r", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_ALIGN_CALIB_PARAM, "", "r", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_D2C_ALIGN_SUPPORT_PROFILE_LIST, "", "r", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_IMU_CALIB_PARAM, "", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_FW_RECORDING_STATE_BOOL, "", "r", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_FW_RECORDING_FILE_SPLIT_DURATION_MIN_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_RECORDING_DESTINATION_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_FW_RECORDING_FORMAT_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_FW_RECORDING_AUDIO_ENABLE_BOOL, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_FW_RECORDING_DEPTH_ENABLE_BOOL, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_SD_CARD_IMAGE_CAPTURE_BOOL, "w", "w", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_VIDEO_GOP_INT, "rw", "rw", vendorAccessor);
        auto recordingDirectoryAccessor = std::make_shared<FwRecordingDirectoryManager>(this, vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_FW_RECORDING_DIRECTORY, "rw", "rw", recordingDirectoryAccessor);
        propertyServer->registerProperty(OB_PROP_RECORDING_BUTTON_USE_CONFIGURED_DIRECTORY_BOOL, "rw", "rw", recordingDirectoryAccessor);
        propertyServer->registerProperty(OB_STRUCT_FW_RECORDING_FILE_NAME, "rw", "rw", recordingDirectoryAccessor);
        propertyServer->registerProperty(OB_PROP_NTP_SERVER_IP, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_NTP_SYNC_INTERVAL_SEC_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_TIME_SYNC_MODE_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_IMU_CAMERA_TIME_SHIFT_ALIGN_MODE_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_SCHEDULED_EXPOSURE_TIME, "w", "w", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_SCHEDULED_I_FRAME_REQUEST_TIME, "w", "w", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_UTC_TSF_ANCHOR, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_QUALITY_INSPECTION_ENABLED_BOOL, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_DEVICE_VOICE_PROMPT_LANGUAGE_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_BLUETOOTH_PAIRING_INFO, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_WIFI_CONFIG, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_DEVICE_WIFI_ENABLE_BOOL, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_BLUETOOTH_CLEAR_PAIRING_INT, "w", "w", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_MASTER_DEVICE_NOTIFY_SLAVE_UPGRADE_BOOL, "w", "w", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_WRIST_WEAR_SIDE_INT, "r", "r", vendorAccessor);
        auto customMetadataManager = std::make_shared<CustomMetadataManager>(this, vendorAccessor);
        propertyServer->registerProperty(OB_STRUCT_CUSTOM_METADATA_JSON, "w", "w", customMetadataManager);
        registerComponent(OB_DEV_COMPONENT_CUSTOM_METADATA_MANAGER, customMetadataManager);
        propertyServer->registerProperty(OB_STRUCT_MULTI_DEVICE_SYNC_CONFIG, "rw", "rw", vendorAccessor);
        registerComponent(OB_DEV_COMPONENT_DEVICE_SYNC_CONFIGURATOR, [this]() {
            static const std::vector<OBMultiDeviceSyncMode> supportedSyncModes = {
                OB_MULTI_DEVICE_SYNC_MODE_PRIMARY,
                OB_MULTI_DEVICE_SYNC_MODE_SECONDARY,
                OB_MULTI_DEVICE_SYNC_MODE_SECONDARY_SYNCED,
                OB_MULTI_DEVICE_SYNC_MODE_NTP_TRIGGERING,
            };
            auto configurator = std::make_shared<DeviceSyncConfigurator>(this, supportedSyncModes);
            (void)configurator->getSyncConfig();
            return configurator;
        });
        propertyServer->registerProperty(OB_PROP_SD_CARD_RECORDING_ENCRYPTION_ENABLE_BOOL, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_SD_CARD_RECORDING_UNIFIED_STORAGE_ENABLE_BOOL, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_SD_CARD_RECORDING_ENCRYPTION_PUBLIC_KEY, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_FW_RECORDING_PROFILE_LIST, "", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_FW_RECORDING_MCAP_TOPIC_LIST, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_FW_RECORDING_PART_LIST, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_ALIGN_CALIB_YAML, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_IMU_CALIB_YAML, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_CONVERTED_CAMERA_CALIB_YAML, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_CONVERTED_IMU_CALIB_YAML, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_EXPORT_LOG, "r", "r", vendorAccessor);
        propertyServer->registerProperty(OB_RAW_DATA_DEVICE_EXTENSION_INFORMATION, "", "r", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_BITRATE_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_DYNAMIC_BITRATE_ENABLE_BOOL, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_COLOR_AE_MAX_EXPOSURE_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_IR_AE_MAX_EXPOSURE_INT, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_IR_BRIGHTNESS_INT, "rw", "rw", vendorAccessor);
        // Temporarily disable EGO6B depth work mode properties.
        // propertyServer->registerProperty(OB_RAW_DATA_DEPTH_ALG_MODE_LIST, "r", "r", vendorAccessor);
        // propertyServer->registerProperty(OB_STRUCT_CURRENT_DEPTH_ALG_MODE, "rw", "rw", vendorAccessor);
        propertyServer->registerProperty(OB_PROP_DEPTH_ALIGN_HARDWARE_BOOL, "rw", "rw", vendorAccessor);

        auto heartbeatPropertyAccessor = std::make_shared<HeartbeatPropertyAccessor>(this);
        propertyServer->registerProperty(OB_PROP_HEARTBEAT_BOOL, "rw", "rw", heartbeatPropertyAccessor);
    }
    registerComponent(OB_DEV_COMPONENT_PROPERTY_SERVER, propertyServer, false);
    registerComponent(OB_DEV_COMPONENT_FW_LOG_MANAGER, [this]() { return std::make_shared<FirmwareLogManager>(this); });
}

void EGO6BDevice::fetchDeviceInfo() {
    auto propertyServer = getPropertyServer();
    BEGIN_TRY_EXECUTE({
        const auto version             = propertyServer->getStructureDataT<OBVersionInfo>(OB_STRUCT_VERSION);
        deviceInfo_->name_             = version.deviceName;
        deviceInfo_->fwVersion_        = version.firmwareVersion;

        // serialNumber is a fixed-width 16-byte protocol field. Do not read it
        // as an unbounded C string: a 16-character serial has no room for a
        // trailing '\0'. Preserve all bytes up to the first embedded terminator.
        const auto *serialBegin = version.serialNumber;
        const auto *serialEnd   = version.serialNumber + sizeof(version.serialNumber);
        const auto *nullPos     = std::find(serialBegin, serialEnd, '\0');
        deviceInfo_->deviceSn_.assign(serialBegin, nullPos);

        LOG_DEBUG("EGO6B serial parsed='{}', length={}, rawByte15=0x{:02X}", deviceInfo_->deviceSn_, deviceInfo_->deviceSn_.size(),
                  static_cast<unsigned int>(static_cast<uint8_t>(version.serialNumber[15])));
        deviceInfo_->asicName_         = version.depthChip;
        deviceInfo_->hwVersion_        = version.hardwareVersion;
        deviceInfo_->type_             = static_cast<uint16_t>(version.deviceType);
        deviceInfo_->supportedSdkVersion_ = version.sdkVersion;
        deviceInfo_->subSystemVersion_ = version.subSystemVersion;
    })
    CATCH_EXCEPTION_AND_EXECUTE({ LOG_WARN("Failed to read EGO6B version structure; using enumeration information"); })

    if(deviceInfo_->name_.find("Orbbec ") == 0) {
        deviceInfo_->name_ = deviceInfo_->name_.substr(7);
    }
    deviceInfo_->fullName_ = deviceInfo_->name_;
    extensionInfo_["AllSensorsUsingSameClock"] = "true";
}

std::vector<std::shared_ptr<IFilter>> EGO6BDevice::createRecommendedPostProcessingFilters(OBSensorType type) {
    utils::unusedVar(type);
    return {};
}

}  // namespace libobsensor
