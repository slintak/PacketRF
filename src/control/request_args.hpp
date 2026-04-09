#pragma once

#include <array>
#include <string_view>

#include "control/request.hpp"

namespace prf::control {

/// Returns a pointer to a decoded request argument by name.
inline const RequestValueView* find_arg(const Request& request, const std::string_view key) {
    for (const auto& arg : request.args) {
        if (arg.key == key) {
            return &arg.value;
        }
    }
    return nullptr;
}

/// Reads an optional boolean argument.
///
/// Missing arguments are reported via `out_present=false` and are not treated
/// as an error. Type mismatch returns false.
inline bool read_bool_optional(
    const Request& request,
    const std::string_view key,
    bool* const out_value,
    bool* const out_present
) {
    if (out_value == nullptr || out_present == nullptr) {
        return false;
    }
    const auto* const value = find_arg(request, key);
    if (value == nullptr) {
        *out_present = false;
        return true;
    }
    *out_present = true;
    return value->as_bool(out_value);
}

/// Reads a required byte-string argument into a fixed-size output buffer.
///
/// Returns false when argument is missing, type does not match, or byte length
/// differs from `N`.
template <size_t N>
inline bool read_fixed_bytes_arg(const Request& request, const std::string_view key, std::array<uint8_t, N>* const out) {
    if (out == nullptr) {
        return false;
    }
    const auto* const value = find_arg(request, key);
    if (value == nullptr) {
        return false;
    }
    std::span<const uint8_t> bytes{};
    if (!value->as_bytes(&bytes) || bytes.size() != N) {
        return false;
    }
    for (size_t i = 0; i < N; ++i) {
        (*out)[i] = bytes[i];
    }
    return true;
}

}  // namespace prf::control
