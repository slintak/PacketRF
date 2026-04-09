#pragma once

#include <cstdint>

namespace prf::control {

/// Authorization policy attached to one control command descriptor.
enum class AuthPolicy : uint8_t {
    /// Command can be executed without signature.
    PublicRead = 0,
    /// Request must be signed by any trusted key.
    Signed = 1,
    /// Request must be signed by a trusted key with admin role.
    AdminOnly = 2,
};

}  // namespace prf::control
