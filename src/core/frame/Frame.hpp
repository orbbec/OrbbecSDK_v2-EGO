// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "IFrame.hpp"
#include "IStreamProfile.hpp"
#include "exception/ObException.hpp"

#include <atomic>
#include <memory>
#include <map>
#include <mutex>
#include <vector>
#include <typeinfo>
#include <utility>

namespace libobsensor {

class logger;
class FrameMemoryPool;
class FrameMemoryAllocator;
struct DeviceInfo;
struct UvcTimestampTrace;
class FrameBackendLifeSpan {
public:
    FrameBackendLifeSpan();
    ~FrameBackendLifeSpan();

private:
    std::shared_ptr<Logger>               logger_;
    std::shared_ptr<FrameMemoryPool>      memoryPool_;
    std::shared_ptr<FrameMemoryAllocator> memoryAllocator_;
};

class FrameSet;
class PointsFrame;
class VideoFrame;
class ColorFrame;
class DisparityFrame;
class DepthFrame;
class IRFrame;
class AccelFrame;
class GyroFrame;
class MagFrame;

using FrameBufferReclaimFunc = std::function<void(void)>;

class Frame : public std::enable_shared_from_this<Frame>, private FrameBackendLifeSpan {
public:
    Frame(uint8_t *data, size_t dataBufSize, OBFrameType type, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
    Frame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
    virtual ~Frame() noexcept;

    OBFrameType getType() const;

    uint64_t       getNumber() const;
    void           setNumber(const uint64_t number);
    size_t         getDataSize() const;
    void           setDataSize(size_t dataSize);
    const uint8_t *getData() const;
    uint8_t       *getDataMutable() const;
    void           updateData(const uint8_t *data, size_t dataSize);
    uint64_t       getTimeStampUsec() const;
    void           setTimeStampUsec(uint64_t ts);
    uint64_t       getSystemTimeStampUsec() const;
    void           setSystemTimeStampUsec(uint64_t ts);
    uint64_t       getSteadyTimeStampUsec() const;
    void           setSteadyTimeStampUsec(uint64_t ts);
    uint64_t       getGlobalTimeStampUsec() const;
    void           setGlobalTimeStampUsec(uint64_t ts);
    bool           isDeviceTimestampFromHost() const;
    void           setDeviceTimestampFromHost(bool enable);

    size_t         getMetadataSize() const;
    void           updateMetadata(const uint8_t *metadata, size_t metadataSize);
    void           appendMetadata(const uint8_t *metadata, size_t metadataSize);
    const uint8_t *getMetadata() const;

    uint8_t *getMetadataMutable() const;  // use with caution, metadata may be changed while other threads are using it
    void     setMetadataSize(size_t metadataSize);

    void setUvcTimestampTrace(std::shared_ptr<UvcTimestampTrace> trace) {
        uvcTimestampTrace_ = std::move(trace);
    }
    const std::shared_ptr<UvcTimestampTrace> &getUvcTimestampTrace() const {
        return uvcTimestampTrace_;
    }

    void    registerMetadataParsers(std::shared_ptr<IFrameMetadataParserContainer> parsers);
    bool    hasMetadata(OBFrameMetadataType type) const;
    int64_t getMetadataValue(OBFrameMetadataType type) const;
    // For metadata derived from the frame payload during capture. Values must be
    // populated before the frame is published to application callbacks.
    void setDerivedMetadataValue(OBFrameMetadataType type, int64_t value);
    bool hasDerivedMetadataValue(OBFrameMetadataType type) const;
    // Populate only during capture, before publishing the frame. Reads never populate the cache.
    void cacheTimestampMetadata(OBFrameMetadataType type);

    void                              setAuthToken(uint64_t token);
    uint64_t                          getAuthToken() const;
    void                              setDeviceInfo(std::shared_ptr<const DeviceInfo> info);
    std::shared_ptr<const DeviceInfo> getDeviceInfo() const;

    std::shared_ptr<const StreamProfile> getStreamProfile() const;
    void                                 setStreamProfile(std::shared_ptr<const StreamProfile> streamProfile);
    OBFormat                             getFormat() const;  // get from stream profile

    virtual void copyInfoFromOther(std::shared_ptr<const Frame> otherFrame);

    template <typename T> bool is() const {
        return std::dynamic_pointer_cast<const T>(shared_from_this()) != nullptr;
    }

    // template <typename T> bool               is(){
    //     return std::dynamic_pointer_cast<T>(shared_from_this()) != nullptr;
    // }

    template <typename T> std::shared_ptr<T> as() {
        if(!is<T>()) {
            THROW_UNSUPPORTED_OPERATION_EXCEPTION("unsupported operation, object's type is not require type");
        }

        return std::dynamic_pointer_cast<T>(shared_from_this());
    }

    template <typename T> std::shared_ptr<const T> as() const {
        if(!is<const T>())
            THROW_UNSUPPORTED_OPERATION_EXCEPTION("unsupported operation, object's type is not require type");

        return std::dynamic_pointer_cast<const T>(shared_from_this());
    }

protected:
    size_t getDataBufSize() const;

protected:
    size_t                                         dataSize_;
    uint64_t                                       number_;
    uint64_t                                       timeStampUsec_;
    uint64_t                                       systemTimeStampUsec_;
    uint64_t                                       steadyTimeStampUsec_;
    uint64_t                                       globalTimeStampUsec_;
    bool                                           deviceTimestampFromHost_{ false };
    size_t                                         metadataSize_;
    uint8_t                                        metadata_[12 + 255];  // standard uvc payload size is 12bytes, add some extra space for metadata
    std::shared_ptr<IFrameMetadataParserContainer> metadataPhasers_;
    std::shared_ptr<const StreamProfile>           streamProfile_;
    uint64_t                                       frameToken_ = 0;
    std::shared_ptr<const DeviceInfo>              deviceInfo_;

    const OBFrameType type_;  // Determined during construction, it is an inherent property of the object and cannot be changed.

private:
    int64_t      timestampMetadata_            = 0;
    int64_t      sensorTimestampMetadata_      = 0;
    mutable bool timestampMetadataValid_       = false;
    mutable bool sensorTimestampMetadataValid_ = false;

    std::map<OBFrameMetadataType, int64_t> derivedMetadataValues_;
    std::shared_ptr<UvcTimestampTrace> uvcTimestampTrace_;

    uint8_t const         *frameData_;
    const size_t           dataBufSize_;
    FrameBufferReclaimFunc bufferReclaimFunc_;
};

// Raw data frames use the generic frame payload, but must retain their
// semantic frame type for ob_frame_get_type() and downstream consumers.
class RawDataFrame : public Frame {
public:
    RawDataFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr)
        : Frame(data, dataBufSize, OB_FRAME_RAW_DATA, std::move(bufferReclaimFunc)) {}
};

class VideoFrame : public Frame {
public:
    VideoFrame(uint8_t *data, size_t dataBufSize, OBFrameType type, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
    VideoFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);

    uint32_t getWidth() const;
    uint32_t getHeight() const;
    uint32_t getFps() const;

    void     setStride(uint32_t stride);
    uint32_t getStride() const;

    void        setPixelType(OBPixelType pixelType);
    OBPixelType getPixelType() const;
    uint8_t     getPixelAvailableBitSize() const;
    void        setPixelAvailableBitSize(uint8_t bitSize);

    virtual void copyInfoFromOther(std::shared_ptr<const Frame> sourceFrame) override;

protected:
    OBPixelType pixelType_;              // 0: depth, 1: disparity for structure light camara, 2: raw phase for tof camara
    uint8_t     availablePixelBitSize_;  // available bit size of each pixel
    uint32_t    stride_ = 0;
};

class ColorFrame : public VideoFrame {
public:
    ColorFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class ColorLeftFrame : public VideoFrame {
public:
    ColorLeftFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class ColorRightFrame : public VideoFrame {
public:
    ColorRightFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class ColorSideLeftFrame : public VideoFrame {
public:
    ColorSideLeftFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class ColorSideRightFrame : public VideoFrame {
public:
    ColorSideRightFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class ColorTopFrame : public VideoFrame {
public:
    ColorTopFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class ColorLeftEyeFrame : public VideoFrame {
public:
    ColorLeftEyeFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class ColorRightEyeFrame : public VideoFrame {
public:
    ColorRightEyeFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class ColorLeftFrontFrame : public VideoFrame {
public:
    ColorLeftFrontFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class ColorRightFrontFrame : public VideoFrame {
public:
    ColorRightFrontFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class DepthFrame : public VideoFrame {
public:
    DepthFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);

    void  setValueScale(float valueScale);
    float getValueScale() const;

    void     setMaxValidDepthValue(uint16_t maxDepthValue);
    uint16_t getMaxValidDepthValue() const;

    virtual void copyInfoFromOther(std::shared_ptr<const Frame> sourceFrame) override;

private:
    float    valueScale_;
    uint16_t maxValidDepthValue_ = 65535;
};

class ConfidenceFrame : public VideoFrame {
public:
    ConfidenceFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class IRFrame : public VideoFrame {
public:
    IRFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr, OBFrameType frameType = OB_FRAME_IR);
};

class IRLeftFrame : public IRFrame {
public:
    IRLeftFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class IRRightFrame : public IRFrame {
public:
    IRRightFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

class PointsFrame : public Frame {
public:
    PointsFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);

    void  setCoordinateValueScale(float valueScale);
    float getCoordinateValueScale() const;

    void     setWidth(uint32_t width);
    uint32_t getWidth() const;

    void     setHeight(uint32_t height);
    uint32_t getHeight() const;

private:
    float    coordValueScale_;  // coordinate value scale, multiply by this value to get actual coordinate value in mm
    uint32_t width_;
    uint32_t height_;
};

class AccelFrame : public Frame {
public:
#pragma pack(push, 1)
    typedef struct {
        OBAccelValue value;  // Acceleration values in three directions (xyz), unit: g (9.80665 m/s^2)
        float        temp;   // Temperature in Celsius
    } Data;
#pragma pack(pop)

public:
    AccelFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr,
              OBFrameType type = OB_FRAME_ACCEL);

    OBAccelValue value() const;
    float        temperature() const;
};

class GyroFrame : public Frame {
public:
#pragma pack(push, 1)
    typedef struct {
        OBGyroValue value;  // Acceleration values in three directions (xyz), unit: dps (degrees per second)
        float       temp;   // Temperature in Celsius
    } Data;
#pragma pack(pop)

public:
    GyroFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr,
              OBFrameType type = OB_FRAME_GYRO);

    OBGyroValue value() const;
    float       temperature() const;
};

template <typename Base, OBFrameType Type> class DirectionalImuFrame final : public Base {
public:
    DirectionalImuFrame(uint8_t *data, size_t size, FrameBufferReclaimFunc reclaim) : Base(data, size, std::move(reclaim), Type) {}
};

using AccelLeftFrame  = DirectionalImuFrame<AccelFrame, OB_FRAME_ACCEL_LEFT>;
using AccelRightFrame = DirectionalImuFrame<AccelFrame, OB_FRAME_ACCEL_RIGHT>;
using GyroLeftFrame   = DirectionalImuFrame<GyroFrame, OB_FRAME_GYRO_LEFT>;
using GyroRightFrame  = DirectionalImuFrame<GyroFrame, OB_FRAME_GYRO_RIGHT>;

class MagFrame : public Frame {
public:
#pragma pack(push, 1)
    typedef struct {
        OBMagValue value;  // Magnetic field values in three directions (xyz)
        float      temp;   // Temperature in Celsius
    } Data;
#pragma pack(pop)

public:
    MagFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);

    OBMagValue value() const;
    float      temperature() const;
};

class MagEncoderFrame : public Frame {
public:
    typedef OBMagEncoderFrameData Data;

public:
    MagEncoderFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
    float    angleDegree() const;
    uint8_t  status() const;
    uint64_t encoderTimestampUs() const;
};

class LiDARPointsFrame : public Frame {
public:
    LiDARPointsFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
};

// Audio (microphone) frame. Buffer holds one delivery chunk of PCM samples (not width*height).
// sampleRate/channelCount/bitsPerSample are read from the bound AudioStreamProfile.
class AudioFrame : public Frame {
public:
    AudioFrame(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);

    uint32_t getSampleRate() const;
    uint32_t getChannelCount() const;
    uint32_t getBitsPerSample() const;
    // Number of samples (per channel) carried in this frame, derived from data size.
    uint32_t getSampleCount() const;
};

class FrameSet : public Frame {
    typedef std::function<bool(void *)> ForeachBack;

public:
    FrameSet(uint8_t *data, size_t dataBufSize, FrameBufferReclaimFunc bufferReclaimFunc = nullptr);
    ~FrameSet() noexcept override;

    uint32_t getCount() const;

    std::shared_ptr<const Frame> getFrame(OBFrameType frameType) const;
    std::shared_ptr<const Frame> getFrame(int index) const;

    std::shared_ptr<Frame> getFrameMutable(OBFrameType frameType) const;
    std::shared_ptr<Frame> getFrameMutable(int index) const;

    // It is recommended to use the rvalue reference interface. If you really need it, you can uncomment the following
    // void pushFrame(std::shared_ptr<Frame> frame);
    void pushFrame(std::shared_ptr<const Frame> &&frame);
    void clearAllFrame();

public:
    void foreachFrame(ForeachBack foreachBack) const;
};

}  // namespace libobsensor
