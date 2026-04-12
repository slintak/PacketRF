#pragma once

#include <cstddef>

#include "npr/common/radio_profile.hpp"

namespace npr::rf {

/// Static registry of supported NPR radio modulation profiles.
class RadioProfileRegistry final {
public:
    /// Finds profile by modulation id.
    /// @return Profile pointer or `nullptr` when id is unknown.
    static const RadioProfile* find(uint8_t modulation_id);
    /// Returns default profile used as fallback.
    static const RadioProfile& default_profile();
    /// Returns contiguous profile array and optional count.
    static const RadioProfile* profiles(size_t* count);
};

}  // namespace npr::rf
