#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <catch2/catch_test_macros.hpp>

#include "npr/callsign_codec.hpp"
#include "npr/common/frame_codec.hpp"
#include "npr/frames.hpp"
#include "npr/protocol.hpp"
#include "npr/common/radio_profile.hpp"
#include "npr/mac/slave_mac_engine.hpp"
#include "npr/uplink_buffer_state.hpp"

namespace {

npr::rf::RadioProfile test_profile() {
    return npr::rf::RadioProfile{
        .modulation_id = 99u,
        .name = "test",
        .modulation_class = npr::rf::ModulationClass::Gfsk,
        .approx_symbol_rate_bps = 0u,
        .tdma_frame_duration_us = 1'000u,
        .tdma_multiframe_x8_duration_us = 8'000u,
        .microslot_duration_us = 100u,
        .reduced_microslot_duration_us = 50u,
        .interslot_margin_us = 10u,
        .max_preamble_bytes = 0u,
        .min_preamble_bytes = 0u,
        .tx_rx_margin_us = 0u,
        .ta_margin_us = 0u,
        .approx_byte_duration_us = 3u,
        .tx_decide_preamble_us = 0u,
        .tx_first_frame_extra_us = 0u,
        .rx_sync_to_top_us = 0u,
        .si4463_config = nullptr,
        .si4463_config_size = 0u,
    };
}

void write_u32_be(uint8_t* const out, const uint32_t value) {
    out[0] = static_cast<uint8_t>((value >> 24u) & 0xFFu);
    out[1] = static_cast<uint8_t>((value >> 16u) & 0xFFu);
    out[2] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
    out[3] = static_cast<uint8_t>(value & 0xFFu);
}

bool make_connect_ack_packet(
    npr::rf::NprFrameCodec& codec,
    const uint8_t callsign_prefix[2],
    const char* callsign_suffix,
    uint8_t assigned_client_id,
    uint8_t* out_packet,
    size_t out_capacity,
    size_t* out_size
) {
    if (out_size != nullptr) {
        *out_size = 0u;
    }
    if (out_packet == nullptr || out_size == nullptr || out_capacity < 100u) {
        return false;
    }

    std::array<uint8_t, 96u> decoded{};
    decoded[0u] = npr::rf::NprFrameCodec::with_even_parity_7bit(npr::protocol::kBroadcastClientId);
    decoded[1u] = npr::protocol::proto_id::kSignaling;
    decoded[2u] = npr::protocol::signaling_type::kConnectAck;
    decoded[3u] = 59u;
    decoded[4u] = assigned_client_id;
    npr::rf::build_callsign_field(callsign_prefix, callsign_suffix, decoded.data() + 5u);
    write_u32_be(decoded.data() + 21u, 0xC0A80041u);  // ip_start
    write_u32_be(decoded.data() + 25u, 3u);           // ip_size
    decoded[29u] = 'M';
    decoded[30u] = 'S';
    write_u32_be(decoded.data() + 45u, 0xC0A80001u);  // modem_ip
    write_u32_be(decoded.data() + 49u, 0xFFFFFF00u);  // subnet
    decoded[53u] = 1u;                                // default_route_active
    write_u32_be(decoded.data() + 54u, 0xC0A80001u);  // default route
    decoded[58u] = 1u;                                // dns active
    write_u32_be(decoded.data() + 59u, 0x08080808u);  // dns
    decoded[63u] = npr::protocol::signaling_type::kEnd;
    decoded[64u] = 0u;

    std::array<uint8_t, 128u> fec{};
    size_t fec_size = 0u;
    if (!codec.encode(decoded.data(), 65u, fec.data(), fec.size(), &fec_size)) {
        return false;
    }
    if (out_capacity < (fec_size + 1u)) {
        return false;
    }
    uint8_t tdma = static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask | npr::protocol::tdma::kTopMask);
    out_packet[0u] = npr::rf::NprFrameCodec::with_even_parity_7bit(tdma);
    std::memcpy(out_packet + 1u, fec.data(), fec_size);
    *out_size = fec_size + 1u;
    return true;
}

bool make_disconnect_ack_packet(
    npr::rf::NprFrameCodec& codec,
    const uint8_t callsign_prefix[2],
    const char* callsign_suffix,
    uint8_t assigned_client_id,
    uint8_t* out_packet,
    size_t out_capacity,
    size_t* out_size
) {
    npr::rf::frames::SignalingDisconnectAckEncodeInput input{};
    std::array<uint8_t, 16u> callsign_field{};
    npr::rf::build_callsign_field(callsign_prefix, callsign_suffix, callsign_field.data());
    input.assigned_client_id = assigned_client_id;
    input.client_callsign_field = callsign_field.data();
    input.top_flag = true;
    input.frame_counter = 0u;
    return npr::rf::frames::SignalingFrame::encode(codec, input, out_packet, out_capacity, out_size);
}

bool make_tdma_alloc_packet(
    npr::rf::NprFrameCodec& codec,
    const npr::rf::frames::TdmaAllocationEntry* entries,
    size_t entry_count,
    uint8_t tdma_low5,
    bool top_flag,
    uint8_t* out_packet,
    size_t out_capacity,
    size_t* out_size
) {
    if (out_size != nullptr) {
        *out_size = 0u;
    }
    if (entries == nullptr || out_packet == nullptr || out_size == nullptr) {
        return false;
    }
    std::array<uint8_t, 128u> decoded{};
    size_t decoded_size = 0u;
    if (!npr::rf::frames::TdmaAllocationFrame::encode(
            entries,
            entry_count,
            decoded.data(),
            decoded.size(),
            &decoded_size
        )) {
        return false;
    }
    decoded[0u] = npr::rf::NprFrameCodec::with_even_parity_7bit(decoded[0u] & 0x7Fu);

    std::array<uint8_t, 256u> fec{};
    size_t fec_size = 0u;
    if (!codec.encode(decoded.data(), decoded_size, fec.data(), fec.size(), &fec_size)) {
        return false;
    }
    if (out_capacity < (fec_size + 1u)) {
        return false;
    }
    uint8_t tdma = static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask | (tdma_low5 & 0x1Fu));
    if (top_flag) {
        tdma = static_cast<uint8_t>(tdma | npr::protocol::tdma::kTopMask);
    }
    out_packet[0u] = npr::rf::NprFrameCodec::with_even_parity_7bit(tdma);
    std::memcpy(out_packet + 1u, fec.data(), fec_size);
    *out_size = fec_size + 1u;
    return true;
}

bool make_ipv4_segment_packet(
    npr::rf::NprFrameCodec& codec,
    uint8_t source_client_id,
    uint8_t packet_counter,
    uint8_t segment_counter,
    bool last_segment,
    const uint8_t* payload,
    size_t payload_size,
    uint8_t* out_packet,
    size_t out_capacity,
    size_t* out_size
) {
    if (
        payload == nullptr ||
        out_packet == nullptr ||
        out_size == nullptr
    ) {
        return false;
    }
    const npr::rf::frames::Ipv4EncodeInput in{
        .client_id = source_client_id,
        .segment_payload = payload,
        .segment_payload_size = payload_size,
        .segmenter_byte = npr::protocol::segmenter::make(packet_counter, last_segment, segment_counter),
        .top_flag = true,
        .uplink_buffer_state = 0u,
    };
    if (!npr::rf::frames::Ipv4Frame::encode(codec, in, out_packet, out_capacity, out_size)) {
        return false;
    }
    if (*out_size == 0u) {
        return false;
    }

    // For scheduler RX tests, craft these packets as downlink frames from master.
    const uint8_t tdma_raw = static_cast<uint8_t>((out_packet[0u] & 0x7Fu) | npr::protocol::tdma::kDirectionMask);
    out_packet[0u] = npr::rf::NprFrameCodec::with_even_parity_7bit(tdma_raw);
    return true;
}

bool decode_ipv4_segment_from_on_air(
    npr::rf::NprFrameCodec& codec,
    const uint8_t* packet,
    size_t packet_size,
    npr::rf::frames::Ipv4SegmentView* out_segment
) {
    if (packet == nullptr || out_segment == nullptr) {
        return false;
    }
    npr::rf::frames::FrameDecoder decoder{&codec};
    npr::rf::frames::DecodedFrame decoded{};
    if (!decoder.decode(packet, packet_size, 0x01u, true, &decoded)) {
        return false;
    }
    if (decoded.kind != npr::rf::frames::FrameKind::Ipv4) {
        return false;
    }
    return npr::rf::frames::Ipv4Frame::decode(decoded.decoded.data(), decoded.decoded_size, out_segment);
}

bool tdma_top_flag_from_on_air(const uint8_t* packet, size_t packet_size, bool* out_top_flag) {
    if (packet == nullptr || packet_size == 0u || out_top_flag == nullptr) {
        return false;
    }
    if (!npr::rf::NprFrameCodec::has_even_parity(packet[0u])) {
        return false;
    }
    const uint8_t tdma_raw = static_cast<uint8_t>(packet[0u] & 0x7Fu);
    *out_top_flag = (tdma_raw & npr::protocol::tdma::kTopMask) != 0u;
    return true;
}

bool tdma_low5_from_on_air(const uint8_t* packet, size_t packet_size, uint8_t* out_low5) {
    if (packet == nullptr || packet_size == 0u || out_low5 == nullptr) {
        return false;
    }
    if (!npr::rf::NprFrameCodec::has_even_parity(packet[0u])) {
        return false;
    }
    constexpr uint8_t kTdmaLow5Mask = 0x1Fu;
    const uint8_t tdma_raw = static_cast<uint8_t>(packet[0u] & 0x7Fu);
    *out_low5 = static_cast<uint8_t>(tdma_raw & kTdmaLow5Mask);
    return true;
}

}  // namespace

TEST_CASE("slave_mac_engine.connect_ack_updates_state") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0xA1u, 0xB2u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(100u);

    std::array<uint8_t, 256u> packet{};
    size_t packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x02u, packet.data(), packet.size(), &packet_size));

    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(packet.data(), packet_size, 1'000u, false, 0u, &rx));
    REQUIRE(rx.network_config_changed);
    REQUIRE(scheduler.connected());
    REQUIRE(scheduler.client_id() == 0x02u);
    REQUIRE(scheduler.who_pending());

    npr::rf::NprNetworkConfig cfg{};
    REQUIRE(scheduler.network_config_snapshot(&cfg));
    REQUIRE(cfg.client_id == 0x02u);
    REQUIRE(cfg.ip_start == 0xC0A80041u);
    REQUIRE(cfg.ip_size == 3u);
}

TEST_CASE("slave_mac_engine.ignores_connect_ack_with_matching_suffix_but_different_prefix") {
    // Regression coverage: suffix-only match is unsafe because different devices
    // can share suffix with different prefix. ACK must match full identity.
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kLocalPrefix[2] = {0xA1u, 0xB2u};
    constexpr uint8_t kOtherPrefix[2] = {0xA1u, 0xB3u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kLocalPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(100u);

    std::array<uint8_t, 256u> packet{};
    size_t packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kOtherPrefix, "OK5VAS-RP", 0x02u, packet.data(), packet.size(), &packet_size));

    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(packet.data(), packet_size, 1'000u, false, 0u, &rx));
    CHECK_FALSE(rx.network_config_changed);
    CHECK_FALSE(scheduler.connected());

    npr::rf::NprNetworkConfig cfg{};
    CHECK_FALSE(scheduler.network_config_snapshot(&cfg));
}

TEST_CASE("slave_mac_engine.disconnect_ack_resets_state") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0xA1u, 0xB2u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(100u);

    std::array<uint8_t, 256u> packet{};
    size_t packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x02u, packet.data(), packet.size(), &packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(packet.data(), packet_size, 1'000u, false, 0u, &rx));
    REQUIRE(scheduler.connected());

    REQUIRE(make_disconnect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x02u, packet.data(), packet.size(), &packet_size));
    rx = {};
    REQUIRE(scheduler.process_received_packet(packet.data(), packet_size, 2'000u, false, 0u, &rx));
    REQUIRE_FALSE(scheduler.connected());
    REQUIRE(rx.network_config_changed);

    npr::rf::NprNetworkConfig cfg{};
    REQUIRE_FALSE(scheduler.network_config_snapshot(&cfg));
}

TEST_CASE("slave_mac_engine.connection_timeout_invalidates_network_config") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0xA1u, 0xB2u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> packet{};
    size_t packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x02u, packet.data(), packet.size(), &packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(packet.data(), packet_size, 100u, false, 0u, &rx));
    REQUIRE(scheduler.connected());

    uint32_t timeout_drops = 0u;
    scheduler.periodic(20'000'101u, &timeout_drops);
    CHECK(timeout_drops == 0u);
    CHECK_FALSE(scheduler.connected());

    npr::rf::NprNetworkConfig cfg{};
    CHECK_FALSE(scheduler.network_config_snapshot(&cfg));
}

TEST_CASE("slave_mac_engine.request_disconnect_emits_unslotted_disconnect_req") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0xA1u, 0xB2u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> packet{};
    size_t packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x02u, packet.data(), packet.size(), &packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(packet.data(), packet_size, 100u, false, 0u, &rx));
    REQUIRE(scheduler.connected());

    scheduler.request_disconnect(1'000u);
    npr::rf::SlaveMacTickInput tick_in{};
    tick_in.now_us = 7'000'000u;
    tick_in.radio_rx_only = false;
    tick_in.slot_alarm_armed = false;
    tick_in.tx_prep_advance_us = 0u;
    npr::rf::SlaveMacTickPlan tick_out{};
    scheduler.tick(tick_in, &tick_out);
    REQUIRE(tick_out.unslotted_action == npr::rf::SlaveMacUnslottedConnectAction::DisconnectReq);

    npr::rf::MacUnslottedTxPlan tx_plan{};
    REQUIRE(scheduler.plan_unslotted_tx(tick_in.now_us, tick_out.unslotted_action, &tx_plan));
    REQUIRE(tx_plan.kind == npr::rf::SlotTxFrameKind::Disconnect);

    npr::rf::frames::FrameDecoder decoder{&codec};
    npr::rf::frames::DecodedFrame decoded{};
    REQUIRE(decoder.decode(tx_plan.frame.data(), tx_plan.frame_size, npr::protocol::kBroadcastClientId, true, &decoded));
    REQUIRE(decoded.kind == npr::rf::frames::FrameKind::Signaling);
    npr::rf::frames::SignalingFrame signaling{};
    REQUIRE(signaling.decode(decoded.decoded.data(), decoded.decoded_size));
    const auto* req = signaling.element_at(0u);
    REQUIRE(req != nullptr);
    REQUIRE(req->kind == npr::rf::frames::SignalingElementKind::DisconnectReq);
}

TEST_CASE("slave_mac_engine.who_cadence_rearms_after_tx") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x12u, 0x34u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> packet{};
    size_t packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x01u, packet.data(), packet.size(), &packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(packet.data(), packet_size, 100u, false, 0u, &rx));
    REQUIRE(scheduler.who_pending());

    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Who, 200u);
    REQUIRE_FALSE(scheduler.who_pending());

    uint32_t timeout_drops = 0u;
    scheduler.periodic(2'000'199u, &timeout_drops);
    REQUIRE_FALSE(scheduler.who_pending());
    scheduler.periodic(2'000'200u, &timeout_drops);
    REQUIRE(scheduler.who_pending());
}

TEST_CASE("slave_mac_engine.slot_plan_uses_internal_demands") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x11u, 0x22u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> packet{};
    size_t packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x01u, packet.data(), packet.size(), &packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(packet.data(), packet_size, 100u, false, 0u, &rx));

    npr::rf::SlaveMacSlotPlanInput in{};
    in.top_flag = true;
    in.now_us = 1'000u;
    in.slot_budget.slot_start_us = 1'000u;
    in.slot_budget.slot_budget_us = 5'000u;
    in.slot_tx_safety_us = 50u;
    in.estimated_ipv4_tx_us = 1'500u;
    in.estimated_signaling_tx_us = 900u;
    in.estimated_null_tx_us = 700u;
    in.allow_ipv4 = false;

    npr::rf::SlaveMacSlotPlanResult out{};
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Who);
    REQUIRE(out.frame_size > 0u);
}

TEST_CASE("slave_mac_engine.ipv4_uplink_queue_and_slot_planning") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x55u, 0x66u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x01u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 100u, false, 0u, &rx));
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Who, 110u);
    REQUIRE(scheduler.connected());

    std::array<uint8_t, 300u> ip_packet{};
    ip_packet[0u] = 0x45u;
    ip_packet[1u] = 0x00u;
    ip_packet[2u] = 0x01u;
    ip_packet[3u] = 0x2Cu;  // total length 300
    for (size_t i = 4u; i < ip_packet.size(); ++i) {
        ip_packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }
    REQUIRE(scheduler.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));
    REQUIRE(scheduler.queued_ipv4_pending_frames() >= 2u);

    npr::rf::SlaveMacSlotPlanInput in{};
    in.top_flag = true;
    in.now_us = 2'000u;
    in.slot_budget.slot_start_us = 2'000u;
    in.slot_budget.slot_budget_us = 8'000u;
    in.slot_tx_safety_us = 50u;
    in.estimated_ipv4_tx_us = 1'500u;
    in.estimated_signaling_tx_us = 900u;
    in.estimated_null_tx_us = 700u;
    in.allow_ipv4 = true;

    npr::rf::SlaveMacSlotPlanResult out{};
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Ipv4, 2'100u);
    REQUIRE(scheduler.queued_ipv4_pending_frames() >= 1u);
}

TEST_CASE("slave_mac_engine.ipv4_slot_planning_emits_following_segments_after_success") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x77u, 0x88u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x01u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 100u, false, 0u, &rx));
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Who, 110u);

    std::array<uint8_t, 253u> ip_packet{};
    ip_packet[0u] = 0x45u;
    ip_packet[1u] = 0x00u;
    ip_packet[2u] = 0x00u;
    ip_packet[3u] = 0xFDu;  // total length 253B -> 252B + 1B segments
    for (size_t i = 4u; i < ip_packet.size(); ++i) {
        ip_packet[i] = static_cast<uint8_t>((0xA0u + i) & 0xFFu);
    }
    REQUIRE(scheduler.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));
    REQUIRE(scheduler.queued_ipv4_pending_frames() == 2u);

    npr::rf::SlaveMacSlotPlanInput in{};
    in.top_flag = true;
    in.now_us = 2'000u;
    in.slot_budget.slot_start_us = 2'000u;
    in.slot_budget.slot_budget_us = 8'000u;
    in.slot_tx_safety_us = 50u;
    in.estimated_ipv4_tx_us = 1'500u;
    in.estimated_signaling_tx_us = 900u;
    in.estimated_null_tx_us = 700u;
    in.allow_ipv4 = true;

    npr::rf::SlaveMacSlotPlanResult out{};
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    npr::rf::frames::Ipv4SegmentView seg0{};
    REQUIRE(decode_ipv4_segment_from_on_air(codec, out.frame.data(), out.frame_size, &seg0));
    REQUIRE(npr::protocol::segmenter::segment_counter(seg0.segmenter) == 0u);
    REQUIRE_FALSE(npr::protocol::segmenter::last_segment(seg0.segmenter));
    REQUIRE(seg0.payload_size == 252u);
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Ipv4, 2'100u);
    REQUIRE(scheduler.queued_ipv4_pending_frames() == 1u);

    in.top_flag = false;
    in.now_us = 2'200u;
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    npr::rf::frames::Ipv4SegmentView seg1{};
    REQUIRE(decode_ipv4_segment_from_on_air(codec, out.frame.data(), out.frame_size, &seg1));
    REQUIRE(npr::protocol::segmenter::segment_counter(seg1.segmenter) == 1u);
    REQUIRE(npr::protocol::segmenter::last_segment(seg1.segmenter));
    REQUIRE(seg1.payload_size >= 1u);
    REQUIRE(seg1.payload[0u] == ip_packet[252u]);
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Ipv4, 2'300u);
    REQUIRE(scheduler.queued_ipv4_pending_frames() == 0u);
}

TEST_CASE("slave_mac_engine.slot_plan_ipv4_top_flag_first_only") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x90u, 0x91u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x01u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 100u, false, 0u, &rx));
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Who, 110u);

    std::array<uint8_t, 253u> ip_packet{};
    ip_packet[0u] = 0x45u;
    ip_packet[1u] = 0x00u;
    ip_packet[2u] = 0x00u;
    ip_packet[3u] = 0xFDu;
    for (size_t i = 4u; i < ip_packet.size(); ++i) {
        ip_packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }
    REQUIRE(scheduler.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));

    npr::rf::SlaveMacSlotPlanInput in{};
    in.top_flag = true;
    in.now_us = 2'000u;
    in.slot_budget.slot_start_us = 2'000u;
    in.slot_budget.slot_budget_us = 8'000u;
    in.slot_tx_safety_us = 50u;
    in.estimated_ipv4_tx_us = 1'500u;
    in.estimated_signaling_tx_us = 900u;
    in.estimated_null_tx_us = 700u;
    in.allow_ipv4 = true;

    npr::rf::SlaveMacSlotPlanResult out{};
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    bool top_flag = false;
    REQUIRE(tdma_top_flag_from_on_air(out.frame.data(), out.frame_size, &top_flag));
    REQUIRE(top_flag);
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Ipv4, 2'100u);

    in.top_flag = false;
    in.now_us = 2'200u;
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    REQUIRE(tdma_top_flag_from_on_air(out.frame.data(), out.frame_size, &top_flag));
    REQUIRE_FALSE(top_flag);
}

TEST_CASE("slave_mac_engine.slot_burst_plan_top_flag_first_only") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x97u, 0x98u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x01u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 100u, false, 0u, &rx));
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Who, 110u);

    std::array<uint8_t, 253u> ip_packet{};
    ip_packet[0u] = 0x45u;
    ip_packet[1u] = 0x00u;
    ip_packet[2u] = 0x00u;
    ip_packet[3u] = 0xFDu;
    for (size_t i = 4u; i < ip_packet.size(); ++i) {
        ip_packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }
    REQUIRE(scheduler.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));

    npr::rf::SlaveMacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 2'000u;
    in.slot_budget.slot_start_us = 2'000u;
    in.slot_budget.slot_budget_us = 8'000u;
    in.slot_tx_safety_us = 50u;
    in.estimated_ipv4_tx_us = 1'500u;
    in.estimated_signaling_tx_us = 900u;
    in.estimated_null_tx_us = 700u;
    in.allow_ipv4 = true;

    npr::rf::SlaveMacSlotBurstPlanResult out{};
    REQUIRE(scheduler.plan_slot_burst_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotBurstPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    REQUIRE(out.continue_burst_after_success);
    REQUIRE(out.estimated_tx_us == 1'500u);
    bool top_flag = false;
    REQUIRE(tdma_top_flag_from_on_air(out.frame.data(), out.frame_size, &top_flag));
    REQUIRE(top_flag);
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Ipv4, 2'100u);

    in.sent_in_slot = 1u;
    in.now_us = 2'200u;
    REQUIRE(scheduler.plan_slot_burst_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotBurstPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    REQUIRE(out.continue_burst_after_success);
    REQUIRE(out.estimated_tx_us == 1'500u);
    REQUIRE(tdma_top_flag_from_on_air(out.frame.data(), out.frame_size, &top_flag));
    REQUIRE_FALSE(top_flag);
}

TEST_CASE("slave_mac_engine.slot_burst_plan_stops_on_slot_budget_or_maintenance_frame") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x99u, 0x9Au};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x01u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 100u, false, 0u, &rx));
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Who, 110u);

    std::array<uint8_t, 253u> ip_packet{};
    ip_packet[0u] = 0x45u;
    ip_packet[1u] = 0x00u;
    ip_packet[2u] = 0x00u;
    ip_packet[3u] = 0xFDu;
    for (size_t i = 4u; i < ip_packet.size(); ++i) {
        ip_packet[i] = static_cast<uint8_t>((0x40u + i) & 0xFFu);
    }
    REQUIRE(scheduler.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));

    npr::rf::SlaveMacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 2'000u;
    in.slot_budget.slot_start_us = 2'000u;
    in.slot_budget.slot_budget_us = 8'000u;
    in.slot_tx_safety_us = 50u;
    in.estimated_ipv4_tx_us = 1'500u;
    in.estimated_signaling_tx_us = 900u;
    in.estimated_null_tx_us = 700u;
    in.allow_ipv4 = true;

    npr::rf::SlaveMacSlotBurstPlanResult out{};
    REQUIRE(scheduler.plan_slot_burst_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotBurstPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    REQUIRE(out.continue_burst_after_success);
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Ipv4, 2'100u);

    in.sent_in_slot = 1u;
    in.now_us = 2'200u;
    REQUIRE(scheduler.plan_slot_burst_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotBurstPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    REQUIRE(out.continue_burst_after_success);
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Ipv4, 2'300u);

    in.sent_in_slot = 2u;
    in.now_us = 2'400u;
    REQUIRE(scheduler.plan_slot_burst_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotBurstPlanStatus::FrameReady);
    REQUIRE_FALSE(out.continue_burst_after_success);
    REQUIRE(out.kind != npr::rf::SlotTxFrameKind::Ipv4);

    in.now_us = 10'000u;
    REQUIRE(scheduler.plan_slot_burst_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotBurstPlanStatus::NoFrame);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::None);
}

TEST_CASE("slave_mac_engine.slot_burst_policy_gates_by_budget_and_max_count") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0xA2u, 0xA3u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));

    npr::rf::SlotTxTimeBudget budget{};
    budget.slot_start_us = 1'000u;
    budget.slot_budget_us = 800u;
    REQUIRE(scheduler.should_continue_slot_burst(0u, 1'200u, budget));
    REQUIRE_FALSE(scheduler.should_continue_slot_burst(0u, 1'800u, budget));

    npr::rf::SlotTxTimeBudget no_budget_limit{};
    no_budget_limit.slot_start_us = 0u;
    no_budget_limit.slot_budget_us = 0u;
    REQUIRE(scheduler.should_continue_slot_burst(15u, 0u, no_budget_limit));
    REQUIRE_FALSE(scheduler.should_continue_slot_burst(16u, 0u, no_budget_limit));
}

TEST_CASE("slave_mac_engine.slot_burst_tx_feedback_applies_policy_and_counters") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0xA4u, 0xA5u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));

    npr::rf::SlotTxTimeBudget budget{};
    budget.slot_start_us = 2'000u;
    budget.slot_budget_us = 1'000u;

    npr::rf::SlaveMacSlotBurstTxFeedback success{};
    success.kind = npr::rf::SlotTxFrameKind::NullFrame;
    success.tx_success = true;
    success.tx_start_us = 2'100u;
    success.tx_done_us = 2'400u;
    success.slot_budget = budget;
    success.estimated_tx_us = 320u;
    success.continue_burst_after_success = true;
    REQUIRE(scheduler.on_slot_burst_tx_result(success));

    npr::rf::SlaveMacSlotBurstTxFeedback overrun = success;
    overrun.tx_start_us = 2'950u;
    overrun.tx_done_us = 3'100u;
    REQUIRE_FALSE(scheduler.on_slot_burst_tx_result(overrun));

    npr::rf::SlaveMacSlotBurstTxFeedback failure = success;
    failure.tx_success = false;
    failure.kind = npr::rf::SlotTxFrameKind::Ipv4;
    REQUIRE_FALSE(scheduler.on_slot_burst_tx_result(failure));

    const npr::rf::NprDiagnosticsSnapshot snap = diagnostics.snapshot();
    REQUIRE(snap.slot_tx_success == 2u);
    REQUIRE(snap.tx_null_count == 2u);
    REQUIRE(snap.slot_tx_failure == 1u);
}

TEST_CASE("slave_mac_engine.slot_burst_plan_result_classification") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0xA6u, 0xA7u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));

    npr::rf::SlaveMacSlotBurstPlanResult plan{};
    plan.status = npr::rf::SlaveMacSlotBurstPlanStatus::NoFrame;
    REQUIRE(
        scheduler.on_slot_burst_plan_result(plan) ==
        npr::rf::SlaveMacSlotBurstPlanAction::Stop
    );

    plan.status = npr::rf::SlaveMacSlotBurstPlanStatus::FrameReady;
    plan.kind = npr::rf::SlotTxFrameKind::Ipv4;
    plan.frame_size = 123u;
    REQUIRE(
        scheduler.on_slot_burst_plan_result(plan) ==
        npr::rf::SlaveMacSlotBurstPlanAction::Transmit
    );

    plan.status = npr::rf::SlaveMacSlotBurstPlanStatus::BuildFailed;
    REQUIRE(
        scheduler.on_slot_burst_plan_result(plan) ==
        npr::rf::SlaveMacSlotBurstPlanAction::Stop
    );

    const npr::rf::NprDiagnosticsSnapshot snap = diagnostics.snapshot();
    REQUIRE(snap.slot_tx_failure == 1u);
}

TEST_CASE("slave_mac_engine.slot_plan_no_frame_when_not_enough_time_for_followup_segment") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x92u, 0x93u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x01u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 100u, false, 0u, &rx));
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Who, 110u);

    std::array<uint8_t, 253u> ip_packet{};
    ip_packet[0u] = 0x45u;
    ip_packet[1u] = 0x00u;
    ip_packet[2u] = 0x00u;
    ip_packet[3u] = 0xFDu;
    for (size_t i = 4u; i < ip_packet.size(); ++i) {
        ip_packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }
    REQUIRE(scheduler.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));

    npr::rf::SlaveMacSlotPlanInput in{};
    in.top_flag = true;
    in.now_us = 2'000u;
    in.slot_budget.slot_start_us = 2'000u;
    in.slot_budget.slot_budget_us = 3'000u;
    in.slot_tx_safety_us = 100u;
    in.estimated_ipv4_tx_us = 1'500u;
    in.estimated_signaling_tx_us = 900u;
    in.estimated_null_tx_us = 700u;
    in.allow_ipv4 = true;

    npr::rf::SlaveMacSlotPlanResult out{};
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Ipv4, 2'100u);

    // Remaining slot time is too short for any frame class including safety guard.
    in.top_flag = false;
    in.now_us = 4'950u;
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::NoFrame);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::None);
}

TEST_CASE("slave_mac_engine.slot_plan_falls_to_null_after_ipv4_queue_drains") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x94u, 0x95u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x01u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 100u, false, 0u, &rx));
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Who, 110u);

    std::array<uint8_t, 253u> ip_packet{};
    ip_packet[0u] = 0x45u;
    ip_packet[1u] = 0x00u;
    ip_packet[2u] = 0x00u;
    ip_packet[3u] = 0xFDu;
    for (size_t i = 4u; i < ip_packet.size(); ++i) {
        ip_packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }
    REQUIRE(scheduler.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));

    npr::rf::SlaveMacSlotPlanInput in{};
    in.top_flag = true;
    in.now_us = 2'000u;
    in.slot_budget.slot_start_us = 2'000u;
    in.slot_budget.slot_budget_us = 8'000u;
    in.slot_tx_safety_us = 50u;
    in.estimated_ipv4_tx_us = 1'500u;
    in.estimated_signaling_tx_us = 900u;
    in.estimated_null_tx_us = 700u;
    in.allow_ipv4 = true;

    npr::rf::SlaveMacSlotPlanResult out{};
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Ipv4, 2'100u);

    in.top_flag = false;
    in.now_us = 2'200u;
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Ipv4, 2'300u);
    REQUIRE(scheduler.queued_ipv4_pending_frames() == 0u);

    // With empty IPv4 queue and no pending signaling, connected slot falls back to NULL.
    in.now_us = 2'400u;
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::NullFrame);
}

// Verifies normal connected/slotted path with fresh sync+allocation.
// Expected: MAC arms slot alarm and does not request unslotted CONNECT traffic.
TEST_CASE("slave_mac_engine.tick_arms_slot_alarm_for_valid_allocation") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x31u, 0x42u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x02u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 10'000u, false, 0u, &rx));

    const npr::rf::frames::TdmaAllocationEntry alloc_entry{
        .client_id = 0x02u,
        .offset_us = 600u,
        .slot_count = 1u,
        .multiframe_period_code = 0u,
        .multiframe_period_id = 0u,
    };
    std::array<uint8_t, 256u> alloc_packet{};
    size_t alloc_packet_size = 0u;
    REQUIRE(make_tdma_alloc_packet(
        codec,
        &alloc_entry,
        1u,
        0u,
        true,
        alloc_packet.data(),
        alloc_packet.size(),
        &alloc_packet_size
    ));
    REQUIRE(scheduler.process_received_packet(alloc_packet.data(), alloc_packet_size, 10'000u, false, 0u, &rx));

    npr::rf::SlaveMacTickInput tick_in{};
    tick_in.now_us = 10'200u;
    tick_in.radio_rx_only = false;
    tick_in.slot_alarm_armed = false;
    tick_in.tx_prep_advance_us = 200u;
    tick_in.sync_tx_stale_limit_us = 5'000u;

    npr::rf::SlaveMacTickPlan tick_out{};
    scheduler.tick(tick_in, &tick_out);
    REQUIRE(tick_out.slot_alarm_action == npr::rf::SlaveMacSlotAlarmAction::Arm);
    REQUIRE(tick_out.slot_target_time_us > tick_in.now_us);
    REQUIRE(tick_out.slot_alarm_time_us <= tick_out.slot_target_time_us);
    REQUIRE(tick_out.unslotted_action == npr::rf::SlaveMacUnslottedConnectAction::None);
}

// Verifies that large TX prep advance can push scheduling past nearest slot.
// Expected: MAC still arms alarm, but targets a later slot (not the immediate one).
TEST_CASE("slave_mac_engine.tick_reports_slot_skip_when_prep_window_misses_nearest_slot") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x31u, 0x42u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x02u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 10'000u, false, 0u, &rx));

    const npr::rf::frames::TdmaAllocationEntry alloc_entry{
        .client_id = 0x02u,
        .offset_us = 600u,
        .slot_count = 1u,
        .multiframe_period_code = 0u,
        .multiframe_period_id = 0u,
    };
    std::array<uint8_t, 256u> alloc_packet{};
    size_t alloc_packet_size = 0u;
    REQUIRE(make_tdma_alloc_packet(
        codec,
        &alloc_entry,
        1u,
        0u,
        true,
        alloc_packet.data(),
        alloc_packet.size(),
        &alloc_packet_size
    ));
    REQUIRE(scheduler.process_received_packet(alloc_packet.data(), alloc_packet_size, 10'000u, false, 0u, &rx));

    uint64_t immediate_slot_us = 0u;
    REQUIRE(scheduler.next_slot_start_us(10'200u, &immediate_slot_us));

    npr::rf::SlaveMacTickInput tick_in{};
    tick_in.now_us = 10'200u;
    tick_in.radio_rx_only = false;
    tick_in.slot_alarm_armed = false;
    tick_in.tx_prep_advance_us = 500u;  // pushes scheduling reference behind nearest slot
    tick_in.sync_tx_stale_limit_us = 5'000u;

    npr::rf::SlaveMacTickPlan tick_out{};
    scheduler.tick(tick_in, &tick_out);
    REQUIRE(tick_out.slot_alarm_action == npr::rf::SlaveMacSlotAlarmAction::Arm);
    REQUIRE(tick_out.slot_target_time_us > immediate_slot_us);
}

// Verifies stale-sync behavior for already connected client.
// Expected: MAC clears armed slot alarm and does not fall back to unslotted CONNECT.
TEST_CASE("slave_mac_engine.tick_clears_stale_sync_without_unslotted_fallback_when_connected") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x31u, 0x42u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x02u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 10'000u, false, 0u, &rx));

    const npr::rf::frames::TdmaAllocationEntry alloc_entry{
        .client_id = 0x02u,
        .offset_us = 600u,
        .slot_count = 1u,
        .multiframe_period_code = 0u,
        .multiframe_period_id = 0u,
    };
    std::array<uint8_t, 256u> alloc_packet{};
    size_t alloc_packet_size = 0u;
    REQUIRE(make_tdma_alloc_packet(
        codec,
        &alloc_entry,
        1u,
        0u,
        true,
        alloc_packet.data(),
        alloc_packet.size(),
        &alloc_packet_size
    ));
    REQUIRE(scheduler.process_received_packet(alloc_packet.data(), alloc_packet_size, 10'000u, false, 0u, &rx));

    npr::rf::SlaveMacTickInput tick_in{};
    tick_in.now_us = 10'200u;
    tick_in.radio_rx_only = false;
    tick_in.slot_alarm_armed = true;
    tick_in.tx_prep_advance_us = 200u;
    tick_in.sync_tx_stale_limit_us = 100u;  // force stale path

    npr::rf::SlaveMacTickPlan tick_out{};
    scheduler.tick(tick_in, &tick_out);
    REQUIRE(tick_out.slot_alarm_action == npr::rf::SlaveMacSlotAlarmAction::Clear);
    REQUIRE(tick_out.unslotted_action == npr::rf::SlaveMacUnslottedConnectAction::None);
}

// Verifies immediate allocation invalidation when fresh alloc frame omits local client ID.
// Expected: previously armed slot alarm is cleared on next tick.
TEST_CASE("slave_mac_engine.tick_clears_slot_alarm_when_fresh_alloc_has_no_local_entry") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x31u, 0x42u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x02u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 10'000u, false, 0u, &rx));

    const npr::rf::frames::TdmaAllocationEntry own_alloc{
        .client_id = 0x02u,
        .offset_us = 600u,
        .slot_count = 1u,
        .multiframe_period_code = 0u,
        .multiframe_period_id = 0u,
    };
    std::array<uint8_t, 256u> alloc_packet{};
    size_t alloc_packet_size = 0u;
    REQUIRE(make_tdma_alloc_packet(
        codec,
        &own_alloc,
        1u,
        0u,
        true,
        alloc_packet.data(),
        alloc_packet.size(),
        &alloc_packet_size
    ));
    REQUIRE(scheduler.process_received_packet(alloc_packet.data(), alloc_packet_size, 10'000u, false, 0u, &rx));

    npr::rf::SlaveMacTickInput tick_in{};
    tick_in.now_us = 10'200u;
    tick_in.radio_rx_only = false;
    tick_in.slot_alarm_armed = false;
    tick_in.tx_prep_advance_us = 200u;
    tick_in.sync_tx_stale_limit_us = 5'000u;

    npr::rf::SlaveMacTickPlan tick_out{};
    scheduler.tick(tick_in, &tick_out);
    REQUIRE(tick_out.slot_alarm_action == npr::rf::SlaveMacSlotAlarmAction::Arm);

    // Next valid allocation frame does not include our client ID -> clear stale allocation immediately.
    const npr::rf::frames::TdmaAllocationEntry other_alloc{
        .client_id = 0x03u,
        .offset_us = 700u,
        .slot_count = 1u,
        .multiframe_period_code = 0u,
        .multiframe_period_id = 0u,
    };
    REQUIRE(make_tdma_alloc_packet(
        codec,
        &other_alloc,
        1u,
        1u,
        true,
        alloc_packet.data(),
        alloc_packet.size(),
        &alloc_packet_size
    ));
    REQUIRE(scheduler.process_received_packet(alloc_packet.data(), alloc_packet_size, 11'000u, false, 0u, &rx));

    tick_in.now_us = 11'050u;
    tick_in.slot_alarm_armed = true;
    tick_out = {};
    scheduler.tick(tick_in, &tick_out);
    REQUIRE(tick_out.slot_alarm_action == npr::rf::SlaveMacSlotAlarmAction::Clear);
    REQUIRE(tick_out.unslotted_action == npr::rf::SlaveMacUnslottedConnectAction::None);
}

// Verifies discovery/wake cadence while node is not yet slotted.
// Expected: first tick asks for CONNECT_REQ, following ticks ask for WAKE probes.
TEST_CASE("slave_mac_engine.tick_drives_unslotted_connect_and_wake_probe") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x01u, 0x02u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    npr::rf::SlaveMacTickInput tick_in{};
    tick_in.now_us = 6'000'000u;
    tick_in.radio_rx_only = false;
    tick_in.slot_alarm_armed = false;
    tick_in.tx_prep_advance_us = 0u;
    tick_in.sync_tx_stale_limit_us = 0u;

    npr::rf::SlaveMacTickPlan tick_out{};
    scheduler.tick(tick_in, &tick_out);
    REQUIRE(tick_out.unslotted_action == npr::rf::SlaveMacUnslottedConnectAction::ConnectReq);

    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::ConnectReq, tick_in.now_us);
    scheduler.on_unslotted_connect_tx_result(tick_out.unslotted_action, true, tick_in.now_us);

    tick_in.now_us = 6'500'000u;
    tick_out = {};
    scheduler.tick(tick_in, &tick_out);
    REQUIRE(tick_out.unslotted_action == npr::rf::SlaveMacUnslottedConnectAction::WakeProbe);

    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::ConnectReq, tick_in.now_us);
    scheduler.on_unslotted_connect_tx_result(tick_out.unslotted_action, true, tick_in.now_us);

    tick_in.now_us = 7'000'000u;
    tick_out = {};
    scheduler.tick(tick_in, &tick_out);
    REQUIRE(tick_out.unslotted_action == npr::rf::SlaveMacUnslottedConnectAction::WakeProbe);
}

// Verifies that unslotted CONNECT frame exports current MAC demand in TDMA low-5 bits.
// Expected: encoded low-5 value equals demand computed from live scheduler state.
TEST_CASE("slave_mac_engine.plan_unslotted_connect_frame_uses_scheduler_state") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x21u, 0x22u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 253u> ip_packet{};
    ip_packet[0u] = 0x45u;
    ip_packet[1u] = 0x00u;
    ip_packet[2u] = 0x00u;
    ip_packet[3u] = 0xFDu;
    for (size_t i = 4u; i < ip_packet.size(); ++i) {
        ip_packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }
    REQUIRE(scheduler.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));

    npr::rf::SlaveMacUnslottedConnectTxPlan tx_plan{};
    constexpr uint64_t kNowUs = 6'000'000u;
    REQUIRE(scheduler.plan_unslotted_connect_frame(kNowUs, npr::rf::SlaveMacUnslottedConnectAction::ConnectReq, &tx_plan));
    REQUIRE(tx_plan.action == npr::rf::SlaveMacUnslottedConnectAction::ConnectReq);
    REQUIRE(tx_plan.kind == npr::rf::SlotTxFrameKind::ConnectReq);
    REQUIRE(tx_plan.frame_size > 0u);

    uint8_t tdma_low5 = 0u;
    REQUIRE(tdma_low5_from_on_air(tx_plan.frame.data(), tx_plan.frame_size, &tdma_low5));
    const uint8_t expected_state = npr::rf::compute_uplink_buffer_state(
        scheduler.should_send_connect_req(kNowUs),
        scheduler.who_pending(),
        scheduler.queued_ipv4_pending_frames()
    );
    REQUIRE(tdma_low5 == expected_state);

    npr::rf::SlaveMacUnslottedConnectTxPlan none_plan{};
    REQUIRE(scheduler.plan_unslotted_connect_frame(kNowUs, npr::rf::SlaveMacUnslottedConnectAction::None, &none_plan));
    REQUIRE(none_plan.frame_size == 0u);
    REQUIRE(none_plan.kind == npr::rf::SlotTxFrameKind::None);
}

// Verifies fast-attack / slow-decay uplink demand smoothing used for allocation requests.
// Expected: demand rises immediately on burst, stays elevated briefly, then decays to zero.
TEST_CASE("slave_mac_engine.uplink_buffer_advertisement_fast_attack_slow_decay") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0x31u, 0x32u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x01u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 100u, false, 0u, &rx));
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Who, 110u);

    std::array<uint8_t, 200u> ip_packet{};
    ip_packet[0u] = 0x45u;
    ip_packet[1u] = 0x00u;
    ip_packet[2u] = 0x00u;
    ip_packet[3u] = 0xC8u;
    for (size_t i = 4u; i < ip_packet.size(); ++i) {
        ip_packet[i] = static_cast<uint8_t>((0xD0u + i) & 0xFFu);
    }
    REQUIRE(scheduler.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));
    REQUIRE(scheduler.queued_ipv4_pending_frames() == 1u);

    npr::rf::SlaveMacSlotPlanInput in{};
    in.top_flag = true;
    in.slot_budget.slot_start_us = 2'000u;
    in.slot_budget.slot_budget_us = 8'000u;
    in.slot_tx_safety_us = 50u;
    in.estimated_ipv4_tx_us = 1'500u;
    in.estimated_signaling_tx_us = 900u;
    in.estimated_null_tx_us = 700u;
    in.allow_ipv4 = true;

    npr::rf::SlaveMacSlotPlanResult out{};
    in.now_us = 2'000u;
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);

    uint8_t low5_first = 0u;
    REQUIRE(tdma_low5_from_on_air(out.frame.data(), out.frame_size, &low5_first));
    REQUIRE(low5_first == 1u);
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Ipv4, 2'100u);
    REQUIRE(scheduler.queued_ipv4_pending_frames() == 0u);

    in.top_flag = false;
    in.now_us = 3'000u;
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::NullFrame);

    uint8_t low5_after_1s = 0u;
    REQUIRE(tdma_low5_from_on_air(out.frame.data(), out.frame_size, &low5_after_1s));
    REQUIRE(low5_after_1s == 1u);

    // Refresh ACK age so connected keepalive CONNECT_REQ does not preempt NULL planning.
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 9'900'000u, false, 0u, &rx));
    scheduler.on_tx_success(npr::rf::SlotTxFrameKind::Who, 9'900'010u);

    in.now_us = 10'100'000u;
    in.slot_budget.slot_start_us = 10'100'000u;
    REQUIRE(scheduler.plan_slot_frame(in, &out));
    REQUIRE(out.status == npr::rf::SlaveMacSlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::NullFrame);

    uint8_t low5_after_decay = 0u;
    REQUIRE(tdma_low5_from_on_air(out.frame.data(), out.frame_size, &low5_after_decay));
    REQUIRE(low5_after_decay == 0u);
}

TEST_CASE("slave_mac_engine.ipv4_diag_distinguishes_active_vs_empty_gap") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0xA1u, 0xB2u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    // Connect as client_id=0x00 so downlink frames from source 0x00 are treated as local.
    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x00u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 100u, false, 0u, &rx));

    std::array<uint8_t, 252u> seg0_payload{};
    seg0_payload.fill(0x11u);
    std::array<uint8_t, 63u> seg3_payload{};
    seg3_payload.fill(0x33u);

    // Build active context via seg0.
    std::array<uint8_t, 384u> frame{};
    size_t frame_size = 0u;
    REQUIRE(make_ipv4_segment_packet(
        codec,
        0x00u,
        0x04u,
        0u,
        false,
        seg0_payload.data(),
        seg0_payload.size(),
        frame.data(),
        frame.size(),
        &frame_size
    ));
    REQUIRE(scheduler.process_received_packet(frame.data(), frame_size, 1'000u, false, 0u, &rx));

    // seg3 for same packet_counter -> gap with active context.
    REQUIRE(make_ipv4_segment_packet(
        codec,
        0x00u,
        0x04u,
        3u,
        true,
        seg3_payload.data(),
        seg3_payload.size(),
        frame.data(),
        frame.size(),
        &frame_size
    ));
    REQUIRE(scheduler.process_received_packet(frame.data(), frame_size, 1'100u, false, 0u, &rx));

    // seg3 for different packet_counter -> gap with empty context.
    REQUIRE(make_ipv4_segment_packet(
        codec,
        0x00u,
        0x05u,
        3u,
        true,
        seg3_payload.data(),
        seg3_payload.size(),
        frame.data(),
        frame.size(),
        &frame_size
    ));
    REQUIRE(scheduler.process_received_packet(frame.data(), frame_size, 1'200u, false, 0u, &rx));

    const npr::rf::NprDiagnosticsSnapshot snap = diagnostics.snapshot();
    REQUIRE(snap.rx_ipv4_segment_count == 3u);
    REQUIRE(snap.rx_ipv4_segment_index_count[0u] == 1u);
    REQUIRE(snap.rx_ipv4_segment_index_count[3u] == 2u);
    REQUIRE(snap.rx_ipv4_last_segment_count == 2u);
    REQUIRE(snap.reassembly_accept_segment_count == 1u);
    REQUIRE(snap.reassembly_drop_gap_count == 2u);
    REQUIRE(snap.reassembly_drop_gap_active_ctx_count == 1u);
    REQUIRE(snap.reassembly_drop_gap_empty_ctx_count == 1u);
}

TEST_CASE("slave_mac_engine.peek_then_consume_downlink_preserves_packet_until_commit") {
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{&diagnostics};
    npr::rf::SlaveMacEngine scheduler{};
    const auto profile = test_profile();
    constexpr uint8_t kPrefix[2] = {0xA1u, 0xB2u};
    REQUIRE(scheduler.init(
        profile,
        diagnostics,
        codec,
        kPrefix,
        "OK5VAS-RP",
        2u,
        3u,
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u
    ));
    scheduler.reset(0u);

    std::array<uint8_t, 256u> ack_packet{};
    size_t ack_packet_size = 0u;
    REQUIRE(make_connect_ack_packet(codec, kPrefix, "OK5VAS-RP", 0x00u, ack_packet.data(), ack_packet.size(), &ack_packet_size));
    npr::rf::SlaveMacRxProcessResult rx{};
    REQUIRE(scheduler.process_received_packet(ack_packet.data(), ack_packet_size, 100u, false, 0u, &rx));

    std::array<uint8_t, 96u> host_packet{};
    host_packet[0u] = 0x45u;
    host_packet[1u] = 0x00u;
    host_packet[2u] = 0x00u;
    host_packet[3u] = static_cast<uint8_t>(host_packet.size());
    host_packet[8u] = 64u;
    host_packet[9u] = 17u;
    host_packet[12u] = 192u;
    host_packet[13u] = 168u;
    host_packet[14u] = 0u;
    host_packet[15u] = 1u;
    host_packet[16u] = 192u;
    host_packet[17u] = 168u;
    host_packet[18u] = 0u;
    host_packet[19u] = 2u;
    for (size_t i = 20u; i < host_packet.size(); ++i) {
        host_packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }

    std::array<uint8_t, 384u> frame{};
    size_t frame_size = 0u;
    REQUIRE(make_ipv4_segment_packet(
        codec,
        0x00u,
        0x08u,
        0u,
        true,
        host_packet.data(),
        host_packet.size(),
        frame.data(),
        frame.size(),
        &frame_size
    ));
    REQUIRE(scheduler.process_received_packet(frame.data(), frame_size, 1'000u, false, 0u, &rx));

    std::array<uint8_t, 128u> first{};
    std::array<uint8_t, 128u> second{};
    size_t first_size = 0u;
    size_t second_size = 0u;
    REQUIRE(scheduler.peek_ipv4_downlink_packet(first.data(), first.size(), &first_size));
    REQUIRE(scheduler.peek_ipv4_downlink_packet(second.data(), second.size(), &second_size));
    REQUIRE(first_size == host_packet.size());
    REQUIRE(second_size == host_packet.size());
    CHECK(std::memcmp(first.data(), host_packet.data(), host_packet.size()) == 0);
    CHECK(std::memcmp(second.data(), host_packet.data(), host_packet.size()) == 0);
    CHECK(scheduler.downlink_queue_size() == 1u);

    REQUIRE(scheduler.consume_ipv4_downlink_packet());
    CHECK(scheduler.downlink_queue_size() == 0u);
    CHECK_FALSE(scheduler.peek_ipv4_downlink_packet(first.data(), first.size(), &first_size));
}
