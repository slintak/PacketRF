#pragma once

#include <cstddef>
#include <cstdint>

namespace npr::protocol {

/// NPR uses 7-bit IDs; MSB is reserved for parity in selected fields.
constexpr uint8_t kClientIdMask = 0x7F;

/// Highest valid connected client id (`0..6`).
constexpr uint8_t kMaxConnectedClientId = 0x06;
/// Reserved discovery client id used before assignment.
constexpr uint8_t kDiscoveryClientId = 0x7E;
/// Broadcast client id.
constexpr uint8_t kBroadcastClientId = 0x7F;
/// Number of reassembly buckets (7 clients + master/other bucket).
constexpr size_t kMaxNetworkNodes = 8u;

/// NPR protocol ids carried in decoded payload byte 0.
namespace proto_id {
constexpr uint8_t kNull = 0x00;
constexpr uint8_t kIpv4 = 0x02;
constexpr uint8_t kSignaling = 0x1E;
constexpr uint8_t kTdmaAllocation = 0x1F;
}  // namespace proto_id

/// TLV type ids for signaling frame payload.
namespace signaling_type {
constexpr uint8_t kWho = 0x01;
constexpr uint8_t kConnectReq = 0x05;
constexpr uint8_t kConnectAck = 0x06;
constexpr uint8_t kConnectNack = 0x07;
constexpr uint8_t kDisconnectReq = 0x0B;
constexpr uint8_t kDisconnectAck = 0x0C;
constexpr uint8_t kEnd = 0xFF;
}  // namespace signaling_type

/// Known CONNECT_NACK reason codes.
namespace nack_reason {
constexpr uint8_t kNotEnoughIps = 0x02;
constexpr uint8_t kMaxClientsReached = 0x03;
}  // namespace nack_reason

/// Bit masks for TDMA byte fields.
namespace tdma {
constexpr uint8_t kDirectionMask = 0x40;
constexpr uint8_t kTopMask = 0x20;
constexpr uint8_t kLow5Mask = 0x1F;
}  // namespace tdma

/// Helpers/constants for segmenter byte format used by NPR IPv4 segmentation.
namespace segmenter {
constexpr uint8_t kPacketCounterShift = 4;
constexpr uint8_t kPacketCounterMask = 0xF0;
constexpr uint8_t kLastMask = 0x08;
constexpr uint8_t kSegmentCounterMask = 0x07;

constexpr uint8_t kPacketCounterModulo = 16;
constexpr uint8_t kMaxSegmentsPerPacket = 8;
constexpr size_t kMaxSegmentPayloadBytes = 252u;
constexpr size_t kMaxPacketBytes = kMaxSegmentsPerPacket * kMaxSegmentPayloadBytes;
constexpr size_t kIpv4MtuBytes = 1500u;

/// Extracts packet-counter nibble from segmenter byte.
constexpr uint8_t packet_counter(const uint8_t segmenter_byte) {
    return static_cast<uint8_t>((segmenter_byte & kPacketCounterMask) >> kPacketCounterShift);
}

/// Returns `true` when segmenter byte marks last segment in packet.
constexpr bool last_segment(const uint8_t segmenter_byte) {
    return (segmenter_byte & kLastMask) != 0u;
}

/// Extracts per-packet segment index from segmenter byte.
constexpr uint8_t segment_counter(const uint8_t segmenter_byte) {
    return static_cast<uint8_t>(segmenter_byte & kSegmentCounterMask);
}

/// Builds segmenter byte from packet counter, last flag and segment counter.
constexpr uint8_t make(
    const uint8_t packet_counter_value,
    const bool is_last_segment,
    const uint8_t segment_counter_value
) {
    return static_cast<uint8_t>(
        ((packet_counter_value & 0x0Fu) << kPacketCounterShift) |
        (is_last_segment ? kLastMask : 0u) |
        (segment_counter_value & kSegmentCounterMask)
    );
}
}  // namespace segmenter

/// Maps source client id to reassembly context index.
/// Connected ids `0..6` map directly; all other values map to master/other bucket.
constexpr size_t reassembly_index_for_client_id(const uint8_t client_id) {
    const uint8_t normalized = static_cast<uint8_t>(client_id & kClientIdMask);
    if (normalized <= kMaxConnectedClientId) {
        return static_cast<size_t>(normalized);
    }
    return kMaxNetworkNodes - 1u;
}

}  // namespace npr::protocol
