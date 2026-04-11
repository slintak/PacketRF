#pragma once

#include <cstddef>
#include <cstdint>

#include "npr/common/frame_codec.hpp"

namespace npr::rf::frames {

/// Borrowed view into decoded IPv4 frame segment payload.
struct Ipv4SegmentView final {
    /// NPR segmenter byte (packet counter + last + segment index).
    uint8_t segmenter = 0u;
    /// Pointer to segment payload bytes inside decoded frame.
    const uint8_t* payload = nullptr;
    /// Number of bytes in @p payload.
    size_t payload_size = 0u;
};

/// Inputs required to encode one NPR IPv4 frame.
struct Ipv4EncodeInput final {
    uint8_t client_id = 0u;
    const uint8_t* segment_payload = nullptr;
    size_t segment_payload_size = 0u;
    uint8_t segmenter_byte = 0u;
    bool top_flag = false;
    uint8_t uplink_buffer_state = 0u;
};

/// Stateless encoder/decoder for protocol-id `kIpv4` frame format.
class Ipv4Frame final {
public:
    /// Parses decoded NPR payload (after FEC decode) as IPv4 segment frame.
    /// @return `true` when layout is valid and @p out_segment is populated.
    static bool decode(const uint8_t* decoded, size_t decoded_size, Ipv4SegmentView* out_segment);

    /// Builds full on-air NPR frame (`TDMA + client-id + encoded payload`).
    /// @return `true` on successful encoding.
    static bool encode(
        const NprFrameCodec& codec,
        const Ipv4EncodeInput& input,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );
};

}  // namespace npr::rf::frames
