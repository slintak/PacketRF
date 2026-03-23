#pragma once

#include "crypto/random_source.hpp"

namespace prf::crypto {

/// Platform device random source backed by HAL entropy implementation.
class DeviceRandomSource final : public IRandomSource {
public:
    bool fill(uint8_t* out, size_t size) override;
};

}  // namespace prf::crypto
