#include "npr/frames/frame_decoder.hpp"

#include "npr/protocol.hpp"

namespace npr::rf::frames {

namespace {

FrameKind classify_protocol(const uint8_t protocol_id) {
    switch (protocol_id) {
        case npr::protocol::proto_id::kIpv4:
            return FrameKind::Ipv4;
        case npr::protocol::proto_id::kSignaling:
            return FrameKind::Signaling;
        case npr::protocol::proto_id::kTdmaAllocation:
            return FrameKind::TdmaAllocation;
        case npr::protocol::proto_id::kNull:
            return FrameKind::NullFrame;
        default:
            return FrameKind::Unsupported;
    }
}

}  // namespace

bool FrameDecoder::decode(
    const uint8_t* const packet,
    const size_t packet_size,
    const uint8_t local_client_id,
    const bool local_connected,
    DecodedFrame* const out_frame
) const {
    if (out_frame == nullptr) {
        return false;
    }
    *out_frame = {};
    if (packet == nullptr || packet_size < 2u || codec_ == nullptr) {
        return false;
    }

    const uint8_t tdma_byte = packet[0u];
    const uint8_t client_id_fec_byte = packet[1u];
    if (!codec_->validate_header_bytes(tdma_byte, client_id_fec_byte)) {
        return false;
    }

    const FecDecodeResult decode = codec_->decode(
        packet + 1u,
        packet_size - 1u,
        out_frame->decoded.data(),
        out_frame->decoded.size()
    );
    if (!decode.ok || decode.decoded_size < 2u) {
        return false;
    }

    out_frame->decoded_size = decode.decoded_size;
    out_frame->is_downlink = ((tdma_byte & npr::protocol::tdma::kDirectionMask) != 0u);
    out_frame->top_flag = ((tdma_byte & npr::protocol::tdma::kTopMask) != 0u);
    out_frame->tdma_low5 = static_cast<uint8_t>(tdma_byte & npr::protocol::tdma::kLow5Mask);
    out_frame->source_client_id = static_cast<uint8_t>(out_frame->decoded[0u] & npr::protocol::kClientIdMask);
    out_frame->protocol_id = out_frame->decoded[1u];
    out_frame->kind = classify_protocol(out_frame->protocol_id);

    out_frame->addressed_to_local =
        (out_frame->source_client_id == local_client_id) ||
        (out_frame->source_client_id == npr::protocol::kBroadcastClientId) ||
        (!local_connected && out_frame->source_client_id == npr::protocol::kDiscoveryClientId) ||
        (!out_frame->is_downlink && out_frame->source_client_id == npr::protocol::kBroadcastClientId);
    out_frame->keep_for_observation =
        (out_frame->kind == FrameKind::Signaling) ||
        (out_frame->kind == FrameKind::TdmaAllocation) ||
        (out_frame->kind == FrameKind::NullFrame);
    return true;
}

}  // namespace npr::rf::frames
