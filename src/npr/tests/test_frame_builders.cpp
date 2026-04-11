#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <catch2/catch_test_macros.hpp>

#include "npr/common/frame_codec.hpp"
#include "npr/frames/frame_decoder.hpp"
#include "npr/frames/ipv4_frame.hpp"
#include "npr/frames/null_frame.hpp"
#include "npr/frames/signaling_frame.hpp"
#include "npr/protocol.hpp"

namespace {

uint32_t read_u32_be(const uint8_t* const data) {
    return
        (static_cast<uint32_t>(data[0]) << 24u) |
        (static_cast<uint32_t>(data[1]) << 16u) |
        (static_cast<uint32_t>(data[2]) << 8u) |
        static_cast<uint32_t>(data[3]);
}

bool decode_frame(
    const npr::rf::NprFrameCodec& codec,
    const uint8_t* frame,
    const size_t frame_size,
    uint8_t* decoded,
    const size_t decoded_capacity,
    size_t* out_decoded_size
) {
    if (out_decoded_size != nullptr) {
        *out_decoded_size = 0u;
    }
    if (frame == nullptr || frame_size < 2u || decoded == nullptr || out_decoded_size == nullptr) {
        return false;
    }
    const auto res = codec.decode(frame + 1u, frame_size - 1u, decoded, decoded_capacity);
    if (!res.ok) {
        return false;
    }
    *out_decoded_size = res.decoded_size;
    return true;
}

}  // namespace

TEST_CASE("frame_builders.connect_request_payload") {
    npr::rf::NprFrameCodec codec{};
    constexpr uint8_t kPrefix[2] = {0x11u, 0x22u};
    npr::rf::frames::SignalingConnectRequestEncodeInput input{};
    input.identity.client_id = npr::protocol::kDiscoveryClientId;
    input.identity.callsign_prefix = kPrefix;
    input.identity.callsign_suffix = "OK5VAS-RP";
    input.requested_ip_size = 1u;
    input.min_requested_ip_size = 3u;
    input.top_flag = true;
    input.uplink_buffer_state = 7u;

    std::array<uint8_t, 384u> frame{};
    size_t frame_size = 0u;
    REQUIRE(npr::rf::frames::SignalingFrame::encode(
        codec,
        input,
        frame.data(),
        frame.size(),
        &frame_size
    ));
    REQUIRE(frame_size > 1u);
    REQUIRE(npr::rf::NprFrameCodec::has_even_parity(frame[0]));
    REQUIRE((frame[0] & npr::protocol::tdma::kTopMask) != 0u);
    REQUIRE((frame[0] & npr::protocol::tdma::kLow5Mask) == 7u);

    std::array<uint8_t, 384u> decoded{};
    size_t decoded_size = 0u;
    REQUIRE(decode_frame(codec, frame.data(), frame_size, decoded.data(), decoded.size(), &decoded_size));
    REQUIRE(decoded_size >= 27u);
    REQUIRE(decoded[1u] == npr::protocol::proto_id::kSignaling);
    REQUIRE(decoded[2u] == npr::protocol::signaling_type::kConnectReq);
    REQUIRE(read_u32_be(decoded.data() + 20u) == 3u);
    REQUIRE(decoded[25u] == npr::protocol::signaling_type::kEnd);
    REQUIRE(decoded[26u] == 0u);
}

TEST_CASE("frame_builders.who_frame_contains_two_who_tlvs") {
    npr::rf::NprFrameCodec codec{};
    constexpr uint8_t kPrefix[2] = {0xAAu, 0x55u};
    npr::rf::frames::SignalingWhoEncodeInput input{};
    input.identity.client_id = 0x02u;
    input.identity.callsign_prefix = kPrefix;
    input.identity.callsign_suffix = "OK5VAS-RP";
    input.network_config.valid = true;
    input.network_config.ip_start = 0xC0A80041u;
    input.network_config.ip_size = 3u;
    input.network_config.modem_ip = 0xC0A80001u;
    input.network_config.master_callsign_field[0] = 0x33u;
    input.network_config.master_callsign_field[1] = 0x44u;
    input.network_config.master_callsign_field[2] = 'M';
    input.network_config.master_callsign_field[3] = 'S';
    input.downlink_rssi_valid = true;
    input.downlink_rssi = 123u;
    input.top_flag = true;
    input.uplink_buffer_state = 4u;

    std::array<uint8_t, 384u> frame{};
    size_t frame_size = 0u;
    REQUIRE(npr::rf::frames::SignalingFrame::encode(
        codec,
        input,
        frame.data(),
        frame.size(),
        &frame_size
    ));

    std::array<uint8_t, 384u> decoded{};
    size_t decoded_size = 0u;
    REQUIRE(decode_frame(codec, frame.data(), frame_size, decoded.data(), decoded.size(), &decoded_size));
    REQUIRE(decoded[1u] == npr::protocol::proto_id::kSignaling);

    npr::rf::frames::SignalingFrame parsed{};
    REQUIRE(parsed.decode(decoded.data(), decoded_size));
    REQUIRE(parsed.element_count() >= 3u);

    const auto* e0 = parsed.element_at(0u);
    REQUIRE(e0 != nullptr);
    REQUIRE(e0->kind == npr::rf::frames::SignalingElementKind::Who);
    REQUIRE(e0->who_valid);
    REQUIRE(e0->who.who_id == input.identity.client_id);
    REQUIRE(e0->who.ip_start == input.network_config.ip_start);
    REQUIRE(e0->who.ip_size == input.network_config.ip_size);
    REQUIRE(e0->who.rssi == input.downlink_rssi);

    const auto* e1 = parsed.element_at(1u);
    REQUIRE(e1 != nullptr);
    REQUIRE(e1->kind == npr::rf::frames::SignalingElementKind::Who);
    REQUIRE(e1->who_valid);
    REQUIRE(e1->who.who_id == npr::protocol::kBroadcastClientId);
    REQUIRE(e1->who.ip_start == input.network_config.modem_ip);
    REQUIRE(e1->who.ip_size == 0u);
}

TEST_CASE("frame_builders.connect_ack_and_nack_downlink_frames") {
    npr::rf::NprFrameCodec codec{};
    constexpr std::array<uint8_t, 16u> kClientCallsign{
        0x11u, 0x22u, 'O', 'K', '1', 'A', 'B', 'C', '-', '1', 0u, 0u, 0u, 0u, 0u, 0u
    };
    constexpr std::array<uint8_t, 16u> kMasterCallsign{
        0x11u, 0x22u, 'O', 'K', '5', 'V', 'A', 'S', '-', 'R', 'P', 0u, 0u, 0u, 0u, 0u
    };

    std::array<uint8_t, 384u> frame{};
    size_t frame_size = 0u;
    npr::rf::frames::SignalingConnectAckEncodeInput ack_input{};
    ack_input.assigned_client_id = 0x03u;
    ack_input.client_callsign_field = kClientCallsign.data();
    ack_input.master_callsign_field = kMasterCallsign.data();
    ack_input.ip_start = 0xC0A80041u;
    ack_input.ip_size = 2u;
    ack_input.modem_ip = 0xC0A80001u;
    ack_input.subnet_mask = 0xFFFFFF00u;
    ack_input.default_route_active = true;
    ack_input.default_route = 0xC0A80001u;
    ack_input.dns_active = true;
    ack_input.dns_value = 0x08080808u;
    ack_input.top_flag = true;
    ack_input.frame_counter = 7u;
    REQUIRE(npr::rf::frames::SignalingFrame::encode(codec, ack_input, frame.data(), frame.size(), &frame_size));

    npr::rf::frames::FrameDecoder decoder{&codec};
    npr::rf::frames::DecodedFrame decoded_frame{};
    REQUIRE(decoder.decode(frame.data(), frame_size, npr::protocol::kBroadcastClientId, true, &decoded_frame));
    REQUIRE(decoded_frame.kind == npr::rf::frames::FrameKind::Signaling);
    REQUIRE(decoded_frame.is_downlink);

    npr::rf::frames::SignalingFrame signaling{};
    REQUIRE(signaling.decode(decoded_frame.decoded.data(), decoded_frame.decoded_size));
    const auto* ack = signaling.element_at(0u);
    REQUIRE(ack != nullptr);
    REQUIRE(ack->kind == npr::rf::frames::SignalingElementKind::ConnectAck);
    REQUIRE(ack->payload[0u] == 0x03u);
    REQUIRE(read_u32_be(ack->payload.data() + 17u) == 0xC0A80041u);

    npr::rf::frames::SignalingConnectNackEncodeInput nack_input{};
    nack_input.client_callsign_field = kClientCallsign.data();
    nack_input.master_callsign_field = kMasterCallsign.data();
    nack_input.reason = npr::protocol::nack_reason::kNotEnoughIps;
    nack_input.top_flag = false;
    nack_input.frame_counter = 9u;
    REQUIRE(npr::rf::frames::SignalingFrame::encode(codec, nack_input, frame.data(), frame.size(), &frame_size));
    REQUIRE(decoder.decode(frame.data(), frame_size, npr::protocol::kBroadcastClientId, true, &decoded_frame));
    REQUIRE(signaling.decode(decoded_frame.decoded.data(), decoded_frame.decoded_size));
    const auto* nack = signaling.element_at(0u);
    REQUIRE(nack != nullptr);
    REQUIRE(nack->kind == npr::rf::frames::SignalingElementKind::ConnectNack);
    REQUIRE(nack->payload[16u] == npr::protocol::nack_reason::kNotEnoughIps);
}

TEST_CASE("frame_builders.master_who_downlink_frame") {
    npr::rf::NprFrameCodec codec{};
    constexpr std::array<uint8_t, 16u> kMasterCallsign{
        0x11u, 0x22u, 'O', 'K', '5', 'V', 'A', 'S', '-', 'R', 'P', 0u, 0u, 0u, 0u, 0u
    };

    std::array<uint8_t, 384u> frame{};
    size_t frame_size = 0u;
    npr::rf::frames::SignalingMasterWhoEncodeInput input{};
    input.master_callsign_field = kMasterCallsign.data();
    input.master_ip = 0xC0A80001u;
    input.top_flag = false;
    input.frame_counter = 5u;
    REQUIRE(npr::rf::frames::SignalingFrame::encode(codec, input, frame.data(), frame.size(), &frame_size));

    npr::rf::frames::FrameDecoder decoder{&codec};
    npr::rf::frames::DecodedFrame decoded_frame{};
    REQUIRE(decoder.decode(frame.data(), frame_size, npr::protocol::kBroadcastClientId, true, &decoded_frame));
    REQUIRE(decoded_frame.kind == npr::rf::frames::FrameKind::Signaling);
    REQUIRE(decoded_frame.is_downlink);

    npr::rf::frames::SignalingFrame signaling{};
    REQUIRE(signaling.decode(decoded_frame.decoded.data(), decoded_frame.decoded_size));
    const auto* who = signaling.element_at(0u);
    REQUIRE(who != nullptr);
    REQUIRE(who->kind == npr::rf::frames::SignalingElementKind::Who);
    REQUIRE(who->who_valid);
    REQUIRE(who->who.who_id == npr::protocol::kBroadcastClientId);
    REQUIRE(who->who.ip_start == 0xC0A80001u);
    REQUIRE(who->who.ip_size == 0u);
}

TEST_CASE("frame_builders.null_and_ipv4") {
    npr::rf::NprFrameCodec codec{};

    std::array<uint8_t, 320u> null_frame{};
    size_t null_size = 0u;
    npr::rf::frames::NullEncodeInput null_input{};
    null_input.client_id = 0x01u;
    null_input.top_flag = false;
    null_input.uplink_buffer_state = 2u;
    REQUIRE(npr::rf::frames::NullFrame::encode(
        codec,
        null_input,
        null_frame.data(),
        null_frame.size(),
        &null_size
    ));
    std::array<uint8_t, 384u> decoded{};
    size_t decoded_size = 0u;
    REQUIRE(decode_frame(codec, null_frame.data(), null_size, decoded.data(), decoded.size(), &decoded_size));
    REQUIRE(npr::rf::frames::NullFrame::decode(decoded.data(), decoded_size));

    const std::array<uint8_t, 5u> seg_payload{0x45u, 0x00u, 0x00u, 0x54u, 0x11u};
    std::array<uint8_t, 384u> ipv4_frame{};
    size_t ipv4_size = 0u;
    npr::rf::frames::Ipv4EncodeInput ipv4_input{};
    ipv4_input.client_id = 0x03u;
    ipv4_input.segment_payload = seg_payload.data();
    ipv4_input.segment_payload_size = seg_payload.size();
    ipv4_input.segmenter_byte = npr::protocol::segmenter::make(1u, true, 0u);
    ipv4_input.top_flag = true;
    ipv4_input.uplink_buffer_state = 3u;
    REQUIRE(npr::rf::frames::Ipv4Frame::encode(
        codec,
        ipv4_input,
        ipv4_frame.data(),
        ipv4_frame.size(),
        &ipv4_size
    ));
    REQUIRE(decode_frame(codec, ipv4_frame.data(), ipv4_size, decoded.data(), decoded.size(), &decoded_size));
    npr::rf::frames::Ipv4SegmentView segment{};
    REQUIRE(npr::rf::frames::Ipv4Frame::decode(decoded.data(), decoded_size, &segment));
    REQUIRE(segment.payload_size >= seg_payload.size());
    REQUIRE(std::memcmp(segment.payload, seg_payload.data(), seg_payload.size()) == 0);
}

TEST_CASE("frame_builders.ipv4_and_null_negative_paths") {
    npr::rf::NprFrameCodec codec{};
    std::array<uint8_t, 16u> out{};
    size_t out_size = 0u;

    npr::rf::frames::NullEncodeInput null_input{};
    null_input.client_id = 0x01u;
    null_input.top_flag = true;
    null_input.uplink_buffer_state = 0u;
    REQUIRE_FALSE(npr::rf::frames::NullFrame::encode(codec, null_input, out.data(), 1u, &out_size));
    REQUIRE_FALSE(npr::rf::frames::NullFrame::decode(nullptr, 0u));

    const std::array<uint8_t, 2u> payload{0x45u, 0x00u};
    npr::rf::frames::Ipv4EncodeInput ipv4{};
    ipv4.client_id = 0x01u;
    ipv4.segment_payload = payload.data();
    ipv4.segment_payload_size = 0u;
    ipv4.segmenter_byte = 0u;
    REQUIRE_FALSE(npr::rf::frames::Ipv4Frame::encode(codec, ipv4, out.data(), out.size(), &out_size));

    ipv4.segment_payload_size = payload.size();
    REQUIRE_FALSE(npr::rf::frames::Ipv4Frame::encode(codec, ipv4, out.data(), 1u, &out_size));

    std::array<uint8_t, 4u> wrong_proto{0x00u, npr::protocol::proto_id::kNull, 0x00u, 0x00u};
    npr::rf::frames::Ipv4SegmentView seg{};
    REQUIRE_FALSE(npr::rf::frames::Ipv4Frame::decode(wrong_proto.data(), wrong_proto.size(), &seg));
    REQUIRE_FALSE(npr::rf::frames::Ipv4Frame::decode(nullptr, 0u, &seg));
}
