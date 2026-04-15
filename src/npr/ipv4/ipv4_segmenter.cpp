#include "npr/ipv4/ipv4_segmenter.hpp"

#include <algorithm>
#include <cstring>

namespace npr::rf {

uint8_t Ipv4Segmenter::segment_count_for_size(const size_t packet_size) {
    if (packet_size == 0u || packet_size > protocol::segmenter::kMaxPacketBytes) {
        return 0u;
    }
    const size_t seg_count = (packet_size + protocol::segmenter::kMaxSegmentPayloadBytes - 1u) /
                             protocol::segmenter::kMaxSegmentPayloadBytes;
    return static_cast<uint8_t>(seg_count);
}

void Ipv4Segmenter::reset() {
    session_ = {};
    next_packet_counter_ = 0u;
}

bool Ipv4Segmenter::start_session(
    const uint8_t* const ipv4_packet,
    const size_t packet_size
) {
    if (
        ipv4_packet == nullptr ||
        packet_size == 0u ||
        packet_size > protocol::segmenter::kMaxPacketBytes
    ) {
        return false;
    }

    session_ = {};
    session_.active = true;
    session_.packet_counter = static_cast<uint8_t>(next_packet_counter_ & 0x0Fu);
    session_.next_segment_counter = 0u;
    session_.total_size = packet_size;
    session_.offset = 0u;
    std::memcpy(session_.packet, ipv4_packet, packet_size);

    next_packet_counter_ = static_cast<uint8_t>((next_packet_counter_ + 1u) & 0x0Fu);
    return true;
}

bool Ipv4Segmenter::active() const {
    return session_.active;
}

bool Ipv4Segmenter::next_segment(Ipv4SegmentView* const out_segment) const {
    if (out_segment == nullptr || !session_.active || session_.offset >= session_.total_size) {
        return false;
    }

    const size_t remaining = session_.total_size - session_.offset;
    const size_t payload_size = std::min(remaining, protocol::segmenter::kMaxSegmentPayloadBytes);
    const bool is_last = (payload_size == remaining);

    out_segment->segmenter = protocol::segmenter::make(
        session_.packet_counter,
        is_last,
        session_.next_segment_counter
    );
    out_segment->payload = session_.packet + session_.offset;
    out_segment->payload_size = payload_size;
    return true;
}

bool Ipv4Segmenter::mark_segment_sent() {
    if (!session_.active || session_.offset >= session_.total_size) {
        return false;
    }
    const size_t remaining = session_.total_size - session_.offset;
    const size_t payload_size = std::min(remaining, protocol::segmenter::kMaxSegmentPayloadBytes);
    session_.offset += payload_size;
    session_.next_segment_counter = static_cast<uint8_t>((session_.next_segment_counter + 1u) & 0x07u);
    if (session_.offset >= session_.total_size) {
        session_.active = false;
    }
    return true;
}

}  // namespace npr::rf
