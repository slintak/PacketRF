#include "npr/frames/ipv4_frame.hpp"

#include <array>
#include <cstring>

#include "npr/protocol.hpp"

namespace npr::rf::frames {

namespace {

constexpr size_t kIpv4PayloadMinBytes = 64u;

bool write_fec_frame(
    const NprFrameCodec& codec,
    const uint8_t* payload,
    const size_t payload_size,
    const bool top_flag,
    const uint8_t uplink_buffer_state,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (out_size != nullptr) {
        *out_size = 0u;
    }
    if (payload == nullptr || out_frame == nullptr || out_size == nullptr || payload_size == 0u) {
        return false;
    }

    std::array<uint8_t, 384u> fec{};
    size_t fec_size = 0u;
    if (!codec.encode(payload, payload_size, fec.data(), fec.size(), &fec_size)) {
        return false;
    }
    if (out_capacity < (fec_size + 1u)) {
        return false;
    }

    uint8_t tdma = static_cast<uint8_t>(uplink_buffer_state & npr::protocol::tdma::kLow5Mask);
    if (top_flag) {
        tdma |= npr::protocol::tdma::kTopMask;
    }
    out_frame[0u] = NprFrameCodec::with_even_parity_7bit(tdma);
    std::memcpy(out_frame + 1u, fec.data(), fec_size);
    *out_size = fec_size + 1u;
    return true;
}

}  // namespace

bool Ipv4Frame::decode(const uint8_t* const decoded, const size_t decoded_size, Ipv4SegmentView* const out_segment) {
    if (out_segment == nullptr) {
        return false;
    }
    *out_segment = {};
    if (decoded == nullptr || decoded_size < 4u) {
        return false;
    }
    if (decoded[1u] != npr::protocol::proto_id::kIpv4) {
        return false;
    }
    out_segment->segmenter = decoded[2u];
    out_segment->payload = decoded + 3u;
    out_segment->payload_size = decoded_size - 3u;
    return (out_segment->payload_size > 0u);
}

bool Ipv4Frame::encode(
    const NprFrameCodec& codec,
    const Ipv4EncodeInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (
        input.segment_payload == nullptr ||
        input.segment_payload_size == 0u ||
        input.segment_payload_size > npr::protocol::segmenter::kMaxSegmentPayloadBytes
    ) {
        return false;
    }

    std::array<uint8_t, 300u> payload{};
    payload[0u] = NprFrameCodec::with_even_parity_7bit(input.client_id);
    payload[1u] = npr::protocol::proto_id::kIpv4;
    payload[2u] = input.segmenter_byte;
    std::memcpy(payload.data() + 3u, input.segment_payload, input.segment_payload_size);

    size_t payload_size = 3u + input.segment_payload_size;
    if (payload_size < kIpv4PayloadMinBytes) {
        payload_size = kIpv4PayloadMinBytes;
    }
    return write_fec_frame(
        codec,
        payload.data(),
        payload_size,
        input.top_flag,
        input.uplink_buffer_state,
        out_frame,
        out_capacity,
        out_size
    );
}

}  // namespace npr::rf::frames
