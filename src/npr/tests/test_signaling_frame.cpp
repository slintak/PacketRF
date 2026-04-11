#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <catch2/catch_test_macros.hpp>

#include "npr/common/frame_codec.hpp"
#include "npr/frames/frame_decoder.hpp"
#include "npr/frames/signaling_frame.hpp"
#include "npr/protocol.hpp"

namespace {

void write_u32_be(uint8_t* out, const uint32_t value) {
    out[0] = static_cast<uint8_t>((value >> 24u) & 0xFFu);
    out[1] = static_cast<uint8_t>((value >> 16u) & 0xFFu);
    out[2] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
    out[3] = static_cast<uint8_t>(value & 0xFFu);
}

void write_u16_le(uint8_t* out, const uint16_t value) {
    out[0] = static_cast<uint8_t>(value & 0xFFu);
    out[1] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
}

}  // namespace

TEST_CASE("signaling_frame.parse_who_payload_and_roundtrip_append") {
    std::array<uint8_t, 64u> payload{};
    npr::rf::frames::WhoPayload who{};
    who.who_id = 0x03u;
    who.callsign_field[0] = 0x11u;
    who.callsign_field[1] = 0x22u;
    who.callsign_field[2] = 'O';
    who.callsign_field[3] = 'K';
    who.ip_start = 0xC0A80041u;
    who.ip_size = 3u;
    who.rssi = 120u;
    who.ber = 17u;
    who.timing_advance = 231;

    size_t pos = 0u;
    REQUIRE(npr::rf::frames::SignalingFrame::append_who_tlv(payload.data(), payload.size(), &pos, who));
    REQUIRE(pos == 32u);

    npr::rf::frames::WhoPayload parsed{};
    REQUIRE(npr::rf::frames::SignalingFrame::parse_who_payload(payload.data() + 2u, 30u, &parsed));
    REQUIRE(parsed.who_id == who.who_id);
    REQUIRE(parsed.callsign_field == who.callsign_field);
    REQUIRE(parsed.ip_start == who.ip_start);
    REQUIRE(parsed.ip_size == who.ip_size);
    REQUIRE(parsed.rssi == who.rssi);
    REQUIRE(parsed.ber == who.ber);
    REQUIRE(parsed.timing_advance == who.timing_advance);
}

TEST_CASE("signaling_frame.parse_who_rejects_invalid_shapes") {
    std::array<uint8_t, 30u> who_payload{};
    who_payload[0] = 0x01u;
    write_u32_be(who_payload.data() + 17u, 0xC0A80041u);
    write_u32_be(who_payload.data() + 21u, 1u);
    who_payload[25u] = 100u;
    write_u16_le(who_payload.data() + 26u, 0u);
    write_u16_le(who_payload.data() + 28u, 200u);

    npr::rf::frames::WhoPayload parsed{};
    REQUIRE(npr::rf::frames::SignalingFrame::parse_who_payload(who_payload.data(), who_payload.size(), &parsed));

    who_payload[0] = 0x20u;
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::parse_who_payload(who_payload.data(), who_payload.size(), &parsed));
}

TEST_CASE("signaling_frame.parses_who_and_end") {
    std::array<uint8_t, 128u> decoded{};
    decoded[0u] = 0x00u;
    decoded[1u] = npr::protocol::proto_id::kSignaling;

    size_t pos = 2u;
    npr::rf::frames::WhoPayload who{};
    who.who_id = 0x02u;
    who.callsign_field[2] = 'O';
    who.callsign_field[3] = 'K';
    who.ip_start = 0xC0A80066u;
    who.ip_size = 2u;
    who.rssi = 100u;
    who.ber = 12u;
    who.timing_advance = 45;
    REQUIRE(npr::rf::frames::SignalingFrame::append_who_tlv(decoded.data(), decoded.size(), &pos, who));
    decoded[pos++] = npr::protocol::signaling_type::kEnd;
    decoded[pos++] = 0u;

    npr::rf::frames::SignalingFrame frame{};
    REQUIRE(frame.decode(decoded.data(), pos));
    REQUIRE(frame.element_count() == 2u);
    const auto* first = frame.element_at(0u);
    REQUIRE(first != nullptr);
    REQUIRE(first->kind == npr::rf::frames::SignalingElementKind::Who);
    REQUIRE(first->who_valid);
    REQUIRE(first->who.who_id == 0x02u);
    const auto* end = frame.element_at(1u);
    REQUIRE(end != nullptr);
    REQUIRE(end->kind == npr::rf::frames::SignalingElementKind::End);
}

TEST_CASE("signaling_frame.parses_connect_ack_payload") {
    std::array<uint8_t, 128u> decoded{};
    decoded[0u] = 0x00u;
    decoded[1u] = npr::protocol::proto_id::kSignaling;

    size_t pos = 2u;
    decoded[pos++] = npr::protocol::signaling_type::kConnectAck;
    decoded[pos++] = 59u;
    decoded[pos++] = 0x03u;
    std::memset(decoded.data() + pos, 0x41, 58u);
    pos += 58u;
    decoded[pos++] = npr::protocol::signaling_type::kEnd;
    decoded[pos++] = 0u;

    npr::rf::frames::SignalingFrame frame{};
    REQUIRE(frame.decode(decoded.data(), pos));
    REQUIRE(frame.element_count() == 2u);
    const auto* ack = frame.element_at(0u);
    REQUIRE(ack != nullptr);
    REQUIRE(ack->kind == npr::rf::frames::SignalingElementKind::ConnectAck);
    REQUIRE(ack->length == 59u);
    REQUIRE(ack->payload[0u] == 0x03u);
}

TEST_CASE("signaling_frame.encode_disconnect_req_and_ack") {
    npr::rf::NprFrameCodec codec{};
    std::array<uint8_t, 256u> out{};
    size_t out_size = 0u;
    const std::array<uint8_t, 2u> prefix{0x11u, 0x22u};

    npr::rf::frames::SignalingDisconnectRequestEncodeInput req{};
    req.identity.client_id = 0x03u;
    req.identity.callsign_prefix = prefix.data();
    req.identity.callsign_suffix = "OK5VAS-10";
    req.top_flag = true;
    req.uplink_buffer_state = 0u;
    REQUIRE(npr::rf::frames::SignalingFrame::encode(codec, req, out.data(), out.size(), &out_size));
    REQUIRE(out_size > 0u);

    npr::rf::frames::FrameDecoder decoder{&codec};
    npr::rf::frames::DecodedFrame decoded{};
    REQUIRE(decoder.decode(out.data(), out_size, npr::protocol::kBroadcastClientId, true, &decoded));
    REQUIRE(decoded.kind == npr::rf::frames::FrameKind::Signaling);
    npr::rf::frames::SignalingFrame signaling{};
    REQUIRE(signaling.decode(decoded.decoded.data(), decoded.decoded_size));
    const auto* disconnect_req = signaling.element_at(0u);
    REQUIRE(disconnect_req != nullptr);
    REQUIRE(disconnect_req->kind == npr::rf::frames::SignalingElementKind::DisconnectReq);
    REQUIRE(disconnect_req->length == 17u);
    REQUIRE((disconnect_req->payload[0u] & npr::protocol::kClientIdMask) == 0x03u);

    const uint8_t callsign_field[16] = {
        0x11u, 0x22u, 'O', 'K', '5', 'V', 'A', 'S', '-', '1', '0', 0, 0, 0, 0, 0
    };
    npr::rf::frames::SignalingDisconnectAckEncodeInput ack{};
    ack.assigned_client_id = 0x03u;
    ack.client_callsign_field = callsign_field;
    ack.top_flag = false;
    ack.frame_counter = 7u;
    REQUIRE(npr::rf::frames::SignalingFrame::encode(codec, ack, out.data(), out.size(), &out_size));
    REQUIRE(out_size > 0u);
    REQUIRE(decoder.decode(out.data(), out_size, npr::protocol::kBroadcastClientId, true, &decoded));
    REQUIRE(decoded.kind == npr::rf::frames::FrameKind::Signaling);
    REQUIRE(signaling.decode(decoded.decoded.data(), decoded.decoded_size));
    const auto* disconnect_ack = signaling.element_at(0u);
    REQUIRE(disconnect_ack != nullptr);
    REQUIRE(disconnect_ack->kind == npr::rf::frames::SignalingElementKind::DisconnectAck);
    REQUIRE(disconnect_ack->length == 17u);
    REQUIRE((disconnect_ack->payload[0u] & npr::protocol::kClientIdMask) == 0x03u);
}

TEST_CASE("signaling_frame.rejects_missing_end") {
    std::array<uint8_t, 64u> decoded{};
    decoded[0u] = 0x00u;
    decoded[1u] = npr::protocol::proto_id::kSignaling;
    decoded[2u] = npr::protocol::signaling_type::kConnectReq;
    decoded[3u] = 0u;

    npr::rf::frames::SignalingFrame frame{};
    REQUIRE_FALSE(frame.decode(decoded.data(), 4u));
}

TEST_CASE("signaling_frame.rejects_wrong_protocol_or_truncated_tlv") {
    {
        std::array<uint8_t, 8u> decoded{};
        decoded[0u] = 0x00u;
        decoded[1u] = npr::protocol::proto_id::kIpv4;
        decoded[2u] = npr::protocol::signaling_type::kEnd;
        decoded[3u] = 0u;
        npr::rf::frames::SignalingFrame frame{};
        REQUIRE_FALSE(frame.decode(decoded.data(), 4u));
    }
    {
        std::array<uint8_t, 8u> decoded{};
        decoded[0u] = 0x00u;
        decoded[1u] = npr::protocol::proto_id::kSignaling;
        decoded[2u] = npr::protocol::signaling_type::kConnectReq;
        decoded[3u] = 5u;  // truncated payload
        decoded[4u] = npr::protocol::signaling_type::kEnd;
        decoded[5u] = 0u;
        npr::rf::frames::SignalingFrame frame{};
        REQUIRE_FALSE(frame.decode(decoded.data(), 6u));
    }
}

TEST_CASE("signaling_frame.accepts_unknown_tlv_type") {
    std::array<uint8_t, 16u> decoded{};
    decoded[0u] = 0x00u;
    decoded[1u] = npr::protocol::proto_id::kSignaling;
    decoded[2u] = 0x55u;  // unknown
    decoded[3u] = 1u;
    decoded[4u] = 0xABu;
    decoded[5u] = npr::protocol::signaling_type::kEnd;
    decoded[6u] = 0u;

    npr::rf::frames::SignalingFrame frame{};
    REQUIRE(frame.decode(decoded.data(), 7u));
    REQUIRE(frame.element_count() == 2u);
    const auto* unknown = frame.element_at(0u);
    REQUIRE(unknown != nullptr);
    REQUIRE(unknown->kind == npr::rf::frames::SignalingElementKind::Unknown);
    REQUIRE(unknown->type == 0x55u);
    REQUIRE(unknown->payload[0u] == 0xABu);
}

TEST_CASE("signaling_frame.rejects_too_many_tlvs") {
    std::array<uint8_t, 64u> decoded{};
    decoded[0u] = 0x00u;
    decoded[1u] = npr::protocol::proto_id::kSignaling;
    size_t pos = 2u;
    for (size_t i = 0u; i < 16u; ++i) {
        decoded[pos++] = npr::protocol::signaling_type::kConnectReq;
        decoded[pos++] = 0u;
    }
    decoded[pos++] = npr::protocol::signaling_type::kEnd;
    decoded[pos++] = 0u;

    npr::rf::frames::SignalingFrame frame{};
    REQUIRE_FALSE(frame.decode(decoded.data(), pos));
}

TEST_CASE("signaling_frame.parse_who_rejects_more_invalid_values") {
    std::array<uint8_t, 30u> who_payload{};
    who_payload[0] = 0x01u;
    write_u32_be(who_payload.data() + 17u, 0xC0A80041u);
    write_u32_be(who_payload.data() + 21u, 1u);
    write_u16_le(who_payload.data() + 26u, 0u);
    write_u16_le(who_payload.data() + 28u, 100u);

    npr::rf::frames::WhoPayload parsed{};

    // ip_start invalid
    write_u32_be(who_payload.data() + 17u, 0u);
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::parse_who_payload(who_payload.data(), who_payload.size(), &parsed));

    // broadcast with non-zero ip_size
    who_payload[0] = npr::protocol::kBroadcastClientId;
    write_u32_be(who_payload.data() + 17u, 0xC0A80001u);
    write_u32_be(who_payload.data() + 21u, 2u);
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::parse_who_payload(who_payload.data(), who_payload.size(), &parsed));

    // client with zero ip_size
    who_payload[0] = 0x01u;
    write_u32_be(who_payload.data() + 21u, 0u);
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::parse_who_payload(who_payload.data(), who_payload.size(), &parsed));

    // TA out of range
    write_u32_be(who_payload.data() + 21u, 1u);
    write_u16_le(who_payload.data() + 28u, static_cast<uint16_t>(25000u));
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::parse_who_payload(who_payload.data(), who_payload.size(), &parsed));
}

TEST_CASE("signaling_frame.append_who_tlv_negative_paths") {
    std::array<uint8_t, 8u> tiny{};
    size_t pos = 0u;
    npr::rf::frames::WhoPayload who{};
    who.who_id = 0x01u;
    who.ip_start = 0xC0A80041u;
    who.ip_size = 1u;
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::append_who_tlv(tiny.data(), tiny.size(), &pos, who));
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::append_who_tlv(nullptr, tiny.size(), &pos, who));
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::append_who_tlv(tiny.data(), tiny.size(), nullptr, who));
}

TEST_CASE("signaling_frame.encode_negative_paths") {
    npr::rf::NprFrameCodec codec{};
    std::array<uint8_t, 64u> out{};
    size_t out_size = 0u;
    const std::array<uint8_t, 2u> prefix{0x11u, 0x22u};

    npr::rf::frames::SignalingConnectRequestEncodeInput req{};
    req.identity.client_id = npr::protocol::kDiscoveryClientId;
    req.identity.callsign_prefix = nullptr;
    req.identity.callsign_suffix = "OK5";
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::encode(codec, req, out.data(), out.size(), &out_size));

    req.identity.callsign_prefix = prefix.data();
    req.identity.callsign_suffix = "OK5";
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::encode(codec, req, out.data(), 1u, &out_size));
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::encode(codec, req, out.data(), out.size(), nullptr));

    npr::rf::frames::SignalingWhoEncodeInput who{};
    who.identity.callsign_prefix = prefix.data();
    who.identity.callsign_suffix = "OK5";
    who.network_config.valid = false;
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::encode(codec, who, out.data(), out.size(), &out_size));

    who.network_config.valid = true;
    who.network_config.ip_start = 0xC0A80041u;
    who.network_config.ip_size = 2u;
    who.network_config.modem_ip = 0xC0A80001u;
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::encode(codec, who, out.data(), 1u, &out_size));
    REQUIRE_FALSE(npr::rf::frames::SignalingFrame::encode(codec, who, out.data(), out.size(), nullptr));
}
