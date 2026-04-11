#include "npr/frames/null_frame.hpp"

#include <array>
#include <cstring>

#include "npr/protocol.hpp"

namespace npr::rf::frames {

namespace {

constexpr size_t kNullPayloadMinBytes = 70u;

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

bool NullFrame::decode(const uint8_t* const decoded, const size_t decoded_size) {
    if (decoded == nullptr || decoded_size < 2u) {
        return false;
    }
    return (decoded[1u] == npr::protocol::proto_id::kNull);
}

bool NullFrame::encode(
    const NprFrameCodec& codec,
    const NullEncodeInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    std::array<uint8_t, 120u> payload{};
    payload[0u] = NprFrameCodec::with_even_parity_7bit(input.client_id);
    payload[1u] = npr::protocol::proto_id::kNull;
    return write_fec_frame(
        codec,
        payload.data(),
        kNullPayloadMinBytes,
        input.top_flag,
        input.uplink_buffer_state,
        out_frame,
        out_capacity,
        out_size
    );
}

}  // namespace npr::rf::frames
