#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "config/config_value.hpp"

namespace prf::config {

/// Accepts any value type without modification.
inline bool validator_noop(ConfigValue* const value) {
    return value != nullptr;
}

/// Normalizes unsigned integer value by bit mask.
template <uint64_t Mask>
inline bool validator_u64_mask(ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    uint64_t raw = 0u;
    if (!value->as_uint64(&raw)) {
        return false;
    }
    *value = ConfigValue(raw & Mask);
    return true;
}

/// Validates unsigned integer inclusive range.
template <uint64_t Min, uint64_t Max>
inline bool validator_u64_range(ConfigValue* const value) {
    static_assert(Min <= Max, "validator_u64_range requires Min <= Max");
    if (value == nullptr) {
        return false;
    }
    uint64_t raw = 0u;
    if (!value->as_uint64(&raw)) {
        return false;
    }
    return raw >= Min && raw <= Max;
}

/// Clamps unsigned integer to inclusive range.
template <uint64_t Min, uint64_t Max>
inline bool validator_u64_clamp(ConfigValue* const value) {
    static_assert(Min <= Max, "validator_u64_clamp requires Min <= Max");
    if (value == nullptr) {
        return false;
    }
    uint64_t raw = 0u;
    if (!value->as_uint64(&raw)) {
        return false;
    }
    if (raw < Min) {
        raw = Min;
    } else if (raw > Max) {
        raw = Max;
    }
    *value = ConfigValue(raw);
    return true;
}

/// Validates string maximum length.
template <size_t MaxLen>
inline bool validator_string_max_len(ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string raw{};
    if (!value->as_string(&raw)) {
        return false;
    }
    return raw.size() <= MaxLen;
}

}  // namespace prf::config

