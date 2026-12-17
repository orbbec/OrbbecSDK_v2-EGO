// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "IProperty.hpp"
#include "IDevice.hpp"

#include <memory>

namespace libobsensor {

// Rejects SD-card recording when both stereo EGO preview streams are active at 60 fps.
class EGORecordingActionAccessor : public IBasicPropertyAccessor {
public:
    EGORecordingActionAccessor(IDevice *owner, std::shared_ptr<IBasicPropertyAccessor> delegate);
    ~EGORecordingActionAccessor() noexcept override = default;

    void setPropertyValue(uint32_t propertyId, const OBPropertyValue &value) override;
    void getPropertyValue(uint32_t propertyId, OBPropertyValue *value) override;
    void getPropertyRange(uint32_t propertyId, OBPropertyRange *range) override;

private:
    bool isStereoEgoDevice() const;
    bool isStereo60FpsPreviewActive() const;

private:
    IDevice                                *owner_;
    std::shared_ptr<IBasicPropertyAccessor> delegate_;
};

}  // namespace libobsensor
