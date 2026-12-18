// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "IFilter.hpp"
#include "ISourcePort.hpp"
#include "IDeviceComponent.hpp"
#include "hid/HidTypes.hpp"
#include "ImuCalculator.hpp"
#include "ImuPayloadDecoder.hpp"
#include "IStreamer.hpp"

#include <atomic>
#include <array>
#include <map>
#include <mutex>

namespace libobsensor {

class ImuStreamer : public IDeviceComponent, public IStreamer {
public:
    ImuStreamer(IDevice *owner, const std::shared_ptr<IDataStreamPort> &backend, const std::shared_ptr<IFilter> &filter,
                std::shared_ptr<IImuCalculator> calculator = nullptr);
    ImuStreamer(IDevice *owner, const std::shared_ptr<IDataStreamPort> &backend, std::vector<std::shared_ptr<IFilter>> filters,
                std::shared_ptr<IImuCalculator> calculator = nullptr);

    // Decoder-based construction: inject the payload decoder directly (e.g. DMC640Decoder) instead of a calculator.
    ImuStreamer(IDevice *owner, const std::shared_ptr<IDataStreamPort> &backend, const std::shared_ptr<IFilter> &filter,
                std::shared_ptr<IImuPayloadDecoder> decoder);
    ImuStreamer(IDevice *owner, const std::shared_ptr<IDataStreamPort> &backend, std::vector<std::shared_ptr<IFilter>> filters,
                std::shared_ptr<IImuPayloadDecoder> decoder, bool directional = false);
    virtual ~ImuStreamer() noexcept override;

    virtual void startStream(std::shared_ptr<const StreamProfile> profile, MutableFrameCallback callback) override;
    virtual void stopStream(std::shared_ptr<const StreamProfile> profile) override;

    IDevice *getOwner() const override;
    static void validateDirectionalControlThread();

private:
    void         initFilters();
    virtual void parseIMUData(std::shared_ptr<Frame> frame);
    virtual void outputFrame(std::shared_ptr<Frame> frame);
    void startDirectional(const std::shared_ptr<const StreamProfile> &profile, MutableFrameCallback callback);
    void stopDirectional(const std::shared_ptr<const StreamProfile> &profile);
    void parseDirectional(const std::shared_ptr<Frame> &frame, const OBHidHeader &header);

    struct Subscription {
        Subscription(std::shared_ptr<const StreamProfile> streamProfile, MutableFrameCallback frameCallback)
            : profile(std::move(streamProfile)), callback(std::move(frameCallback)) {}

        std::shared_ptr<const StreamProfile> profile;
        MutableFrameCallback callback;
        uint64_t sinceUs = 0;
        std::mutex deliveryMutex;
    };
    struct SourceState {
        uint64_t frameNumber = 0;
        uint64_t previousTimestamp = 0;
        uint16_t previousCounter = 0;
        unsigned warmup = 8;
        bool seen = false;
    };
    struct ImuSettings {
        int odr = 0;
        int range = 0;
    };

private:
    IDevice                              *owner_;
    std::shared_ptr<IDataStreamPort>      backend_;
    std::vector<std::shared_ptr<IFilter>> filters_;
    std::shared_ptr<IImuPayloadDecoder>   decoder_;
    bool directional_ = false;
    std::mutex directionalControlMutex_;
    std::array<std::shared_ptr<Subscription>, 4> subscriptions_{};
    std::array<SourceState, 2> sources_{};
    std::array<ImuSettings, 2> settings_{};
    uint64_t sessionSinceUs_ = 0;

    std::mutex                                                           cbMtx_;
    std::map<std::shared_ptr<const StreamProfile>, MutableFrameCallback> callbacks_;

    std::atomic_bool running_;
    uint64_t         frameIndex_;
    int32_t          ignoreLeadingFrameCount_ = 0;
};
}  // namespace libobsensor
