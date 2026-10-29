// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "IProperty.hpp"

namespace libobsensor {

class EgoImuCalibYamlAccessor : public IRawDataAccessor {
public:
    explicit EgoImuCalibYamlAccessor(std::shared_ptr<IRawDataAccessor> rawAccessor);
    ~EgoImuCalibYamlAccessor() noexcept override = default;

    void getRawData(uint32_t propertyId, GetDataCallback callback) override;
    void setRawData(uint32_t propertyId, const std::vector<uint8_t> &data) override;

private:
    std::vector<uint8_t> readRawProperty(uint32_t propertyId) const;
    std::string          convertImuYamlForUser(const std::string &rawImuYaml, const std::string &convertParamsJson) const;

private:
    std::shared_ptr<IRawDataAccessor> rawAccessor_;
};

}  // namespace libobsensor
