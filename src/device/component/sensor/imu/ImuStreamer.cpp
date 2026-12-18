// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#include "ImuStreamer.hpp"
#include "IDevice.hpp"
#include "hid/SharedDataStreamPort.hpp"
#include "property/InternalProperty.hpp"

#include "frame/Frame.hpp"
#include "frame/FrameFactory.hpp"
#include "stream/StreamProfile.hpp"
#include "logger/LoggerInterval.hpp"
#include "utils/Utils.hpp"
#include "publicfilters/IMUCorrector.hpp"
#include <cstring>
#include <exception>

namespace libobsensor {

const size_t IMU_FILTER_FRAME_QUEUE_SIZE = 100;

namespace {
thread_local bool inDirectionalImuCallback = false;

size_t directionalSlot(OBStreamType type) {
    switch(type) {
    case OB_STREAM_ACCEL_LEFT:  return 0;
    case OB_STREAM_GYRO_LEFT:   return 1;
    case OB_STREAM_ACCEL_RIGHT: return 2;
    case OB_STREAM_GYRO_RIGHT:  return 3;
    default: THROW_INVALID_PARAM_EXCEPTION("Expected a directional IMU stream profile");
    }
}

struct ImuCallbackScope {
    ImuCallbackScope() { inDirectionalImuCallback = true; }
    ~ImuCallbackScope() { inDirectionalImuCallback = false; }
};
}  // namespace

ImuStreamer::ImuStreamer(IDevice *owner, const std::shared_ptr<IDataStreamPort> &backend, const std::shared_ptr<IFilter> &filter,
                         std::shared_ptr<IImuCalculator> imuCalculator)
    : ImuStreamer(owner, backend, std::vector<std::shared_ptr<IFilter>>({ filter }), imuCalculator) {}

ImuStreamer::ImuStreamer(IDevice *owner, const std::shared_ptr<IDataStreamPort> &backend, std::vector<std::shared_ptr<IFilter>> filters,
                         std::shared_ptr<IImuCalculator> imuCalculator)
    : owner_(owner), backend_(backend), filters_(std::move(filters)), running_(false), frameIndex_(0) {

    if(!imuCalculator) {
        // default to ICM42668P
        imuCalculator = std::make_shared<ImuCalculatorICM42668P>();
    }
    // Wrap the legacy calculator in the calculator-based decoder to keep existing devices' behavior unchanged.
    decoder_ = std::make_shared<LegacyImuCalculatorDecoder>(imuCalculator);

    initFilters();

    LOG_DEBUG("ImuStreamer created");
}

ImuStreamer::ImuStreamer(IDevice *owner, const std::shared_ptr<IDataStreamPort> &backend, const std::shared_ptr<IFilter> &filter,
                         std::shared_ptr<IImuPayloadDecoder> decoder)
    : ImuStreamer(owner, backend, std::vector<std::shared_ptr<IFilter>>({ filter }), decoder) {}

ImuStreamer::ImuStreamer(IDevice *owner, const std::shared_ptr<IDataStreamPort> &backend, std::vector<std::shared_ptr<IFilter>> filters,
                         std::shared_ptr<IImuPayloadDecoder> decoder, bool directional)
    : owner_(owner), backend_(backend), filters_(std::move(filters)), decoder_(std::move(decoder)), directional_(directional),
      running_(false), frameIndex_(0) {

    if(!decoder_) {
        // default to legacy int16 register format with ICM42668P calculator
        decoder_ = std::make_shared<LegacyImuCalculatorDecoder>(std::make_shared<ImuCalculatorICM42668P>());
    }

    initFilters();

    LOG_DEBUG("ImuStreamer created: directional={}, groupSize={}", directional_, decoder_ ? decoder_->groupSize() : 0);
}

void ImuStreamer::initFilters() {
    auto iter = filters_.begin();
    while(iter != filters_.end()) {
        (*iter)->resizeFrameQueue(IMU_FILTER_FRAME_QUEUE_SIZE);
        auto nextIter = iter + 1;
        if(nextIter == filters_.end()) {
            (*iter)->setCallback([this](std::shared_ptr<Frame> frame) { outputFrame(frame); });
        }
        else {
            (*iter)->setCallback([nextIter](std::shared_ptr<Frame> frame) { (*nextIter)->pushFrame(frame); });
        }

        iter++;
    }
}

ImuStreamer::~ImuStreamer() noexcept {
    {
        std::lock_guard<std::mutex> lock(cbMtx_);
        callbacks_.clear();
    }

    if(running_) {
        TRY_EXECUTE(backend_->stopStream());
        for(auto &filter: filters_) {
            filter->reset();
        }
        running_ = false;
    }
}

void ImuStreamer::startStream(std::shared_ptr<const StreamProfile> sp, MutableFrameCallback callback) {
    if(directional_) {
        startDirectional(sp, std::move(callback));
        return;
    }
    {
        std::lock_guard<std::mutex> lock(cbMtx_);
        callbacks_[sp] = callback;
        if(running_) {
            return;
        }
    }
    frameIndex_ = 1;  // frame number start from 1

    // Some devices report incorrect timestamps in the first few IMU frames.
    // Although the actual number of affected frames may vary, discarding
    // the first 8 frames provides a consistent safeguard against invalid timing data
    ignoreLeadingFrameCount_ = 8;

    int retry = 3;
    do {
        try {
            backend_->startStream([this](std::shared_ptr<Frame> frame) { ImuStreamer::parseIMUData(frame); });
            break;
        }
        catch(const libobsensor::libobsensor_exception &e) {  // Only retry when socket is not ready
            LOG_ERROR("ImuStreamer start failed");
            std::string msg = e.getMessage();
            // TODO:
            if(msg.find("socket is not ready & timeout") != std::string::npos && --retry > 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }

            throw;
        }
    } while(retry > 0);

    running_ = true;
}

void ImuStreamer::stopStream(std::shared_ptr<const StreamProfile> sp) {
    if(directional_) {
        stopDirectional(sp);
        return;
    }
    LOG_DEBUG("ImuStreamer stop....");
    {
        std::lock_guard<std::mutex> lock(cbMtx_);
        auto                        iter = callbacks_.find(sp);
        if(iter == callbacks_.end()) {
            THROW_ITEM_NOT_FOUND_EXCEPTION("Stop stream failed, stream profile not found.");
        }

        callbacks_.erase(iter);
        if(!callbacks_.empty()) {
            return;
        }
    }
    LOG_DEBUG("ImuStreamer stop backend....");
    backend_->stopStream();

    LOG_DEBUG("ImuStreamer reset filters....");
    for(auto &filter: filters_) {
        filter->reset();
    }
    running_    = false;
    frameIndex_ = 1;  // reset frame number
    LOG_DEBUG("ImuStreamer stop finished.");
}

void ImuStreamer::parseIMUData(std::shared_ptr<Frame> frame) {
    auto data     = frame->getData();
    auto dataSize = frame->getDataSize();
    if(dataSize < sizeof(OBHidHeader)) {
        return;
    }

    OBHidHeader rawHeader{};
    std::memcpy(&rawHeader, data, sizeof(rawHeader));
    const auto *header = &rawHeader;

    if(header->reportId != OB_HID_REPORT_ID_IMU) {
        return;
    }
    if(directional_) {
        parseDirectional(frame, *header);
        return;
    }

    // Strictly validate the group length reported by firmware against what the injected decoder expects.
    const size_t groupSize = decoder_->groupSize();
    if(header->groupLen != groupSize) {
        LOG_WARN_INTVL("Imu header is invalid, drop imu package!, unexpected groupLen. groupLen={}, expected={}, groupCount={}, dataSize={}", header->groupLen,
                       groupSize, header->groupCount, dataSize);
        return;
    }

    const auto computeDataSize = sizeof(OBHidHeader) + groupSize * header->groupCount;
    if(dataSize < computeDataSize) {
        LOG_WARN_INTVL("Imu header is invalid, drop imu package!, invalid data size. dataSize={}, computeDataSize={}, groupCount={}", dataSize, computeDataSize,
                       header->groupCount);
        return;
    }

    int32_t discardCount = 0;
    if(ignoreLeadingFrameCount_ > 0) {
        discardCount = ignoreLeadingFrameCount_;
        if(ignoreLeadingFrameCount_ > header->groupCount) {
            discardCount = header->groupCount;
        }
        //  Discard the first few frames provides a consistent safeguard against invalid timing data
        LOG_DEBUG("Discard the first few IMU frames. Received count: {}, left count: {}, discard count: {}", header->groupCount, ignoreLeadingFrameCount_,
                  discardCount);
        ignoreLeadingFrameCount_ -= discardCount;
        if(discardCount >= header->groupCount) {
            // no any more data for this package
            return;
        }
    }

    std::shared_ptr<const AccelStreamProfile> accelStreamProfile;
    std::shared_ptr<const GyroStreamProfile>  gyroStreamProfile;
    std::shared_ptr<const MagStreamProfile>   magStreamProfile;
    {
        std::lock_guard<std::mutex> lock(cbMtx_);
        for(const auto &iter: callbacks_) {
            if(iter.first->is<libobsensor::AccelStreamProfile>()) {
                accelStreamProfile = iter.first->as<libobsensor::AccelStreamProfile>();
            }
            else if(iter.first->is<libobsensor::GyroStreamProfile>()) {
                gyroStreamProfile = iter.first->as<libobsensor::GyroStreamProfile>();
            }
            else if(iter.first->is<libobsensor::MagStreamProfile>()) {
                magStreamProfile = iter.first->as<libobsensor::MagStreamProfile>();
            }
        }
    }

    uint8_t *imuOrgData = (uint8_t *)data + sizeof(OBHidHeader);
    for(int groupIndex = discardCount; groupIndex < header->groupCount; groupIndex++) {
        auto frameSet = FrameFactory::createFrameSet();

        const uint8_t   *group    = imuOrgData + static_cast<size_t>(groupIndex) * groupSize;
        uint8_t          accelFsr = accelStreamProfile ? static_cast<uint8_t>(accelStreamProfile->getFullScaleRange()) : uint8_t(0);
        uint8_t          gyroFsr  = gyroStreamProfile ? static_cast<uint8_t>(gyroStreamProfile->getFullScaleRange()) : uint8_t(0);
        DecodedImuSample sample   = decoder_->decode(group, accelFsr, gyroFsr);

        uint64_t timestamp   = ((uint64_t)sample.timestamp[0] | ((uint64_t)sample.timestamp[1] << 32));
        auto     sysTspUs    = frame->getSystemTimeStampUsec();
        auto     steadyTspUs = frame->getSteadyTimeStampUsec();
        auto     frameIndex  = frameIndex_++;

        if(accelStreamProfile) {
            auto accelFrame     = FrameFactory::createFrameFromStreamProfile(accelStreamProfile);
            auto accelFrameData = (AccelFrame::Data *)accelFrame->getData();

            accelFrameData->value.x = sample.accel[0];
            accelFrameData->value.y = sample.accel[1];
            accelFrameData->value.z = sample.accel[2];
            accelFrameData->temp    = sample.temperature;

            accelFrame->setNumber(frameIndex);
            accelFrame->setTimeStampUsec(timestamp);
            accelFrame->setSystemTimeStampUsec(sysTspUs);
            accelFrame->setSteadyTimeStampUsec(steadyTspUs);
            frameSet->pushFrame(accelFrame);
        }

        if(gyroStreamProfile) {
            auto gyroFrame         = FrameFactory::createFrameFromStreamProfile(gyroStreamProfile);
            auto gyroFrameData     = (GyroFrame::Data *)gyroFrame->getData();
            gyroFrameData->value.x = sample.gyro[0];
            gyroFrameData->value.y = sample.gyro[1];
            gyroFrameData->value.z = sample.gyro[2];
            gyroFrameData->temp    = sample.temperature;

            gyroFrame->setNumber(frameIndex);
            gyroFrame->setTimeStampUsec(timestamp);
            gyroFrame->setSystemTimeStampUsec(sysTspUs);
            gyroFrame->setSteadyTimeStampUsec(steadyTspUs);
            frameSet->pushFrame(gyroFrame);
        }

        if(magStreamProfile && sample.hasMag) {
            auto magFrame         = FrameFactory::createFrameFromStreamProfile(magStreamProfile);
            auto magFrameData     = (MagFrame::Data *)magFrame->getData();
            magFrameData->value.x = sample.mag[0];
            magFrameData->value.y = sample.mag[1];
            magFrameData->value.z = sample.mag[2];
            magFrameData->temp    = sample.temperature;

            magFrame->setNumber(frameIndex);
            magFrame->setTimeStampUsec(timestamp);
            magFrame->setSystemTimeStampUsec(sysTspUs);
            magFrame->setSteadyTimeStampUsec(steadyTspUs);
            frameSet->pushFrame(magFrame);
        }
        if(!filters_.empty()) {
            filters_.front()->pushFrame(frameSet);
        }
        else {
            outputFrame(frameSet);
        }
    }
}

void ImuStreamer::validateDirectionalControlThread() {
    if(inDirectionalImuCallback || SharedDataStreamPort::isDispatchThread()) {
        THROW_WRONG_API_CALL_SEQUENCE_EXCEPTION("Start or stop directional IMU streams outside the frame callback");
    }
}

void ImuStreamer::startDirectional(const std::shared_ptr<const StreamProfile> &profile, MutableFrameCallback callback) {
    validateDirectionalControlThread();
    const size_t slot = directionalSlot(profile->getType());
    const size_t kind = slot % 2;
    std::lock_guard<std::mutex> control(directionalControlMutex_);
    bool sameKindActive;
    {
        std::lock_guard<std::mutex> lock(cbMtx_);
        if(subscriptions_[slot]) {
            THROW_WRONG_API_CALL_SEQUENCE_EXCEPTION("Directional IMU stream is already started");
        }
        sameKindActive = subscriptions_[kind] || subscriptions_[kind + 2];
        if(!running_) {
            sources_ = {};
        }
    }

    auto props = owner_->getPropertyServer();
    const auto odrProperty = kind == 0 ? OB_PROP_ACCEL_ODR_INT : OB_PROP_GYRO_ODR_INT;
    const auto rangeProperty = kind == 0 ? OB_PROP_ACCEL_FULL_SCALE_INT : OB_PROP_GYRO_FULL_SCALE_INT;
    ImuSettings requested;
    if(kind == 0) {
        auto typed = profile->as<AccelStreamProfile>();
        requested.odr = typed->getSampleRate();
        requested.range = typed->getFullScaleRange();
    }
    else {
        auto typed = profile->as<GyroStreamProfile>();
        requested.odr = typed->getSampleRate();
        requested.range = typed->getFullScaleRange();
    }
    if(sameKindActive && (settings_[kind].odr != requested.odr || settings_[kind].range != requested.range)) {
        THROW_INVALID_PARAM_EXCEPTION("Left and right IMU streams of the same kind require matching sample rates and ranges");
    }
    const auto subscription = std::make_shared<Subscription>(profile, std::move(callback));
    const bool first = !running_;
    LOG_DEBUG("Starting directional IMU stream: streamType={}, slot={}, kind={}, odr={}, range={}, first={}, sameKindActive={}",
              static_cast<int>(profile->getType()), slot, kind, requested.odr, requested.range, first, sameKindActive);
    bool backendStarted = false;
    bool accelSwitchAttempted = false;
    bool gyroSwitchAttempted = false;
    bool odrAttempted = false;
    bool rangeAttempted = false;
    int previousOdr = 0;
    int previousRange = 0;
    try {
        if(!sameKindActive) {
            previousOdr = props->getPropertyValueT<int>(odrProperty);
            previousRange = props->getPropertyValueT<int>(rangeProperty);
            if(previousOdr != requested.odr) {
                odrAttempted = true;
                props->setPropertyValueT(odrProperty, requested.odr);
            }
            if(previousRange != requested.range) {
                rangeAttempted = true;
                props->setPropertyValueT(rangeProperty, requested.range);
            }
        }
        if(first) {
            backend_->startStream([this](std::shared_ptr<Frame> frame) { parseIMUData(frame); });
            backendStarted = true;
            accelSwitchAttempted = true;
            props->setPropertyValueT(OB_PROP_ACCEL_SWITCH_BOOL, true);
            gyroSwitchAttempted = true;
            props->setPropertyValueT(OB_PROP_GYRO_SWITCH_BOOL, true);
        }
    }
    catch(...) {
        if(gyroSwitchAttempted) {
            TRY_EXECUTE(props->setPropertyValueT(OB_PROP_GYRO_SWITCH_BOOL, false));
        }
        if(accelSwitchAttempted) {
            TRY_EXECUTE(props->setPropertyValueT(OB_PROP_ACCEL_SWITCH_BOOL, false));
        }
        if(backendStarted) {
            TRY_EXECUTE(backend_->stopStream());
        }
        if(rangeAttempted) {
            TRY_EXECUTE(props->setPropertyValueT(rangeProperty, previousRange));
        }
        if(odrAttempted) {
            TRY_EXECUTE(props->setPropertyValueT(odrProperty, previousOdr));
        }
        throw;
    }

    std::lock_guard<std::mutex> lock(cbMtx_);
    settings_[kind] = requested;
    subscription->sinceUs = utils::getHostTimestampUs().steadyTimeUs;
    if(first) {
        sessionSinceUs_ = subscription->sinceUs;
    }
    subscriptions_[slot] = subscription;
    running_ = true;
    const size_t activeSources = (subscriptions_[0] || subscriptions_[1] ? 1 : 0) + (subscriptions_[2] || subscriptions_[3] ? 1 : 0);
    LOG_DEBUG("Directional IMU stream started: streamType={}, activeSources={}, backendStarted={}", static_cast<int>(profile->getType()), activeSources, first);
}

void ImuStreamer::stopDirectional(const std::shared_ptr<const StreamProfile> &profile) {
    validateDirectionalControlThread();
    const size_t slot = directionalSlot(profile->getType());
    std::lock_guard<std::mutex> control(directionalControlMutex_);
    std::shared_ptr<Subscription> removed;
    bool last = true;
    {
        std::lock_guard<std::mutex> lock(cbMtx_);
        if(!subscriptions_[slot]) {
            return;
        }
        removed = std::move(subscriptions_[slot]);
        for(const auto &subscription: subscriptions_) {
            if(subscription) {
                last = false;
                break;
            }
        }
        if(last) {
            running_ = false;
        }
    }
    {
        // Wait for delivery already in progress. Callback-initiated control is rejected before taking lifecycle locks.
        std::lock_guard<std::mutex> delivery(removed->deliveryMutex);
    }
    if(!last) {
        LOG_DEBUG("Directional IMU stream stopped: streamType={}, backend remains active", static_cast<int>(profile->getType()));
        return;
    }

    std::exception_ptr failure;
    try {
        auto props = owner_->getPropertyServer();
        try {
            props->setPropertyValueT(OB_PROP_GYRO_SWITCH_BOOL, false);
        }
        catch(...) {
            failure = std::current_exception();
        }
        props->setPropertyValueT(OB_PROP_ACCEL_SWITCH_BOOL, false);
    }
    catch(...) {
        if(!failure) {
            failure = std::current_exception();
        }
    }
    try {
        backend_->stopStream();
    }
    catch(...) {
        if(!failure) {
            failure = std::current_exception();
        }
    }
    if(failure) {
        std::rethrow_exception(failure);
    }
    LOG_DEBUG("Last directional IMU stream stopped: streamType={}, backend stopped", static_cast<int>(profile->getType()));
}

void ImuStreamer::parseDirectional(const std::shared_ptr<Frame> &frame, const OBHidHeader &header) {
    const size_t groupSize = decoder_->groupSize();
    const size_t payloadSize = frame->getDataSize() - sizeof(OBHidHeader);
    if(groupSize != sizeof(OBHidImuSample) || header.groupLen != groupSize || header.groupCount == 0 || header.groupCount > payloadSize / groupSize) {
        LOG_WARN_INTVL("Invalid directional IMU report: groupLen={}, count={}, payloadSize={}", header.groupLen, header.groupCount, payloadSize);
        return;
    }
    const auto *payload = frame->getData() + sizeof(OBHidHeader);
    const size_t sourceOffset = offsetof(OBHidImuSample, source_id);
    const uint8_t packetSource = payload[sourceOffset];
    if(packetSource > 1) {
        LOG_WARN_INTVL("Unexpected directional IMU source {}", packetSource);
        return;
    }
    for(size_t i = 1; i < header.groupCount; ++i) {
        if(payload[i * groupSize + sourceOffset] != packetSource) {
            LOG_WARN_INTVL("Directional IMU report contains more than one source");
            return;
        }
    }

    for(size_t i = 0; i < header.groupCount; ++i) {
        const auto *group = payload + i * groupSize;
        const uint8_t source = packetSource;
        std::array<std::shared_ptr<Subscription>, 2> targets;
        DecodedImuSample sample;
        uint64_t frameNumber;
        {
            std::lock_guard<std::mutex> lock(cbMtx_);
            if(!running_ || frame->getSteadyTimeStampUsec() < sessionSinceUs_) {
                return;
            }
            targets = { { subscriptions_[source * 2], subscriptions_[source * 2 + 1] } };
            sample = decoder_->decode(group, static_cast<uint8_t>(settings_[0].range), static_cast<uint8_t>(settings_[1].range));
            LOG_DEBUG_INTVL_MS(1000,
                               "Directional IMU packet: source={}, groupCount={}, groupLen={}, frameCounter={}, timestampUs={}, accel=({:.4f},{:.4f},{:.4f})g, gyro=({:.4f},{:.4f},{:.4f})dps, temperatureC={:.2f}, flags=0x{:02X}",
                               source, header.groupCount, header.groupLen, sample.frameCounter, sample.deviceTimestampUs,
                               sample.accel[0], sample.accel[1], sample.accel[2], sample.gyro[0], sample.gyro[1], sample.gyro[2], sample.temperature,
                               static_cast<unsigned int>(group[offsetof(OBHidImuSample, flags)]));
            auto &state = sources_[source];
            const auto delta = static_cast<uint16_t>(sample.frameCounter - state.previousCounter);
            if(state.seen && (delta != 1 || sample.deviceTimestampUs < state.previousTimestamp)) {
                LOG_WARN_INTVL("Directional IMU discontinuity: source={}, counter={}, previous={}", source, sample.frameCounter, state.previousCounter);
            }
            state.previousCounter = sample.frameCounter;
            state.previousTimestamp = sample.deviceTimestampUs;
            state.seen = true;
            if(state.warmup > 0) {
                --state.warmup;
                continue;
            }
            frameNumber = ++state.frameNumber;
        }
        for(size_t kind = 0; kind < targets.size(); ++kind) {
            const auto &target = targets[kind];
            if(!target || frame->getSteadyTimeStampUsec() < target->sinceUs) {
                continue;
            }
            auto output = FrameFactory::createFrameFromStreamProfile(target->profile);
            if(kind == 0) {
                auto *data = reinterpret_cast<AccelFrame::Data *>(output->getDataMutable());
                data->value = { sample.accel[0], sample.accel[1], sample.accel[2] };
                data->temp = sample.temperature;
            }
            else {
                auto *data = reinterpret_cast<GyroFrame::Data *>(output->getDataMutable());
                data->value = { sample.gyro[0], sample.gyro[1], sample.gyro[2] };
                data->temp = sample.temperature;
            }
            output->setNumber(frameNumber);
            output->setTimeStampUsec(sample.deviceTimestampUs);
            output->setSystemTimeStampUsec(frame->getSystemTimeStampUsec());
            output->setSteadyTimeStampUsec(frame->getSteadyTimeStampUsec());
            std::lock_guard<std::mutex> delivery(target->deliveryMutex);
            {
                std::lock_guard<std::mutex> lock(cbMtx_);
                if(subscriptions_[source * 2 + kind] != target) {
                    continue;
                }
            }
            ImuCallbackScope scope;
            TRY_EXECUTE(target->callback(output));
        }
    }
}

void ImuStreamer::outputFrame(std::shared_ptr<Frame> frame) {
    if(!frame) {
        return;
    }
    std::map<std::shared_ptr<const StreamProfile>, MutableFrameCallback> callbacks;
    {
        std::lock_guard<std::mutex> lock(cbMtx_);
        callbacks = callbacks_;
    }

    for(auto &callback: callbacks) {
        std::shared_ptr<Frame> callbackFrame = frame;
        if(frame->is<FrameSet>()) {
            auto frameSet  = frame->as<FrameSet>();
            auto frameType = utils::mapStreamTypeToFrameType(callback.first->getType());
            callbackFrame  = frameSet->getFrameMutable(frameType);
            if(!callbackFrame) {
                continue;
            }
        }
        if(callbackFrame->getFormat() != callback.first->getFormat()) {
            continue;
        }
        callback.second(callbackFrame);
    }
}

IDevice *ImuStreamer::getOwner() const {
    return owner_;
}

}  // namespace libobsensor
