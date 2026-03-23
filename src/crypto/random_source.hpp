#pragma once

#include <cstddef>
#include <cstdint>

namespace prf::crypto {

/// Entropy source abstraction used for key generation.
///
/// The implementation may read from hardware RNG, TRNG, or deterministic test vectors.
class IRandomSource {
public:
    virtual ~IRandomSource() = default;

    /// Fills output buffer with random bytes.
    ///
    /// @param out Destination buffer.
    /// @param size Number of bytes requested.
    /// @return `true` on success.
    virtual bool fill(uint8_t* out, size_t size) = 0;
};

}  // namespace prf::crypto
