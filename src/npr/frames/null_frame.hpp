#pragma once

#include <cstddef>
#include <cstdint>

#include "npr/common/frame_codec.hpp"

namespace npr::rf::frames {

/// Inputs required to encode one NULL maintenance frame.
struct NullEncodeInput final {
    uint8_t client_id = 0u;
    bool top_flag = false;
    uint8_t uplink_buffer_state = 0u;
};

/// Stateless encoder/decoder for protocol-id `kNull` frame format.
class NullFrame final {
public:
    /// Validates decoded payload as a NULL frame body.
    static bool decode(const uint8_t* decoded, size_t decoded_size);

    /// Builds full on-air NULL frame.
    /// @return `true` on successful encoding.
    static bool encode(
        const NprFrameCodec& codec,
        const NullEncodeInput& input,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );
};

}  // namespace npr::rf::frames
