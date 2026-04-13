#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "npr/common/radio_profile.hpp"
#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "net/pool/pool_manager.hpp"
#include "npr/frames/frame_decoder.hpp"
#include "npr/frames/ipv4_frame.hpp"
#include "npr/frames/signaling_frame.hpp"
#include "npr/frames/tdma_allocation_frame.hpp"
#include "npr/mac/master_mac_engine.hpp"
#include "npr/protocol.hpp"

namespace {

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("npr_master_pool_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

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

bool decode_signaling_frame(
    npr::rf::NprFrameCodec& codec,
    const uint8_t* packet,
    const size_t packet_size,
    npr::rf::frames::DecodedFrame* out_frame,
    npr::rf::frames::SignalingFrame* out_signaling
) {
    if (packet == nullptr || out_frame == nullptr || out_signaling == nullptr) {
        return false;
    }
    npr::rf::frames::FrameDecoder decoder{&codec};
    if (!decoder.decode(packet, packet_size, npr::protocol::kBroadcastClientId, true, out_frame)) {
        return false;
    }
    if (out_frame->kind != npr::rf::frames::FrameKind::Signaling) {
        return false;
    }
    return out_signaling->decode(out_frame->decoded.data(), out_frame->decoded_size);
}

bool decode_allocation_frame(
    npr::rf::NprFrameCodec& codec,
    const uint8_t* packet,
    const size_t packet_size,
    npr::rf::frames::DecodedFrame* out_frame,
    npr::rf::frames::TdmaAllocationFrame* out_alloc
) {
    if (packet == nullptr || out_frame == nullptr || out_alloc == nullptr) {
        return false;
    }
    npr::rf::frames::FrameDecoder decoder{&codec};
    if (!decoder.decode(packet, packet_size, npr::protocol::kBroadcastClientId, true, out_frame)) {
        return false;
    }
    if (out_frame->kind != npr::rf::frames::FrameKind::TdmaAllocation) {
        return false;
    }
    return out_alloc->decode(out_frame->decoded.data(), out_frame->decoded_size);
}

bool make_connect_req_packet_with_client_id(
    npr::rf::NprFrameCodec& codec,
    const uint8_t source_client_id,
    const uint8_t callsign_prefix[2],
    const char* callsign_suffix,
    const uint32_t requested_ip_size,
    uint8_t* out_packet,
    const size_t out_capacity,
    size_t* out_size
) {
    npr::rf::frames::SignalingConnectRequestEncodeInput input{};
    input.identity.client_id = source_client_id;
    input.identity.callsign_prefix = callsign_prefix;
    input.identity.callsign_suffix = callsign_suffix;
    input.requested_ip_size = requested_ip_size;
    input.min_requested_ip_size = 2u;
    input.top_flag = true;
    input.uplink_buffer_state = 0u;
    return npr::rf::frames::SignalingFrame::encode(codec, input, out_packet, out_capacity, out_size);
}

bool make_connect_req_packet(
    npr::rf::NprFrameCodec& codec,
    const uint8_t callsign_prefix[2],
    const char* callsign_suffix,
    const uint32_t requested_ip_size,
    uint8_t* out_packet,
    const size_t out_capacity,
    size_t* out_size
) {
    return make_connect_req_packet_with_client_id(
        codec,
        npr::protocol::kDiscoveryClientId,
        callsign_prefix,
        callsign_suffix,
        requested_ip_size,
        out_packet,
        out_capacity,
        out_size
    );
}

bool make_who_packet(
    npr::rf::NprFrameCodec& codec,
    const uint8_t client_id,
    const uint8_t callsign_prefix[2],
    const char* callsign_suffix,
    const uint32_t ip_start,
    const uint32_t ip_size,
    uint8_t* out_packet,
    const size_t out_capacity,
    size_t* out_size
) {
    npr::rf::frames::SignalingWhoEncodeInput input{};
    input.identity.client_id = client_id;
    input.identity.callsign_prefix = callsign_prefix;
    input.identity.callsign_suffix = callsign_suffix;
    input.network_config.valid = true;
    input.network_config.client_id = client_id;
    input.network_config.ip_start = ip_start;
    input.network_config.ip_size = ip_size;
    input.network_config.modem_ip = 0xC0A80001u;
    input.top_flag = true;
    input.uplink_buffer_state = 0u;
    return npr::rf::frames::SignalingFrame::encode(codec, input, out_packet, out_capacity, out_size);
}

bool make_disconnect_req_packet(
    npr::rf::NprFrameCodec& codec,
    const uint8_t client_id,
    const uint8_t callsign_prefix[2],
    const char* callsign_suffix,
    uint8_t* out_packet,
    const size_t out_capacity,
    size_t* out_size
) {
    npr::rf::frames::SignalingDisconnectRequestEncodeInput input{};
    input.identity.client_id = client_id;
    input.identity.callsign_prefix = callsign_prefix;
    input.identity.callsign_suffix = callsign_suffix;
    input.top_flag = true;
    input.uplink_buffer_state = 0u;
    return npr::rf::frames::SignalingFrame::encode(codec, input, out_packet, out_capacity, out_size);
}

bool process_connect_and_who(
    npr::rf::MasterMacEngine& engine,
    npr::rf::NprFrameCodec& codec,
    const uint8_t client_id,
    const uint8_t callsign_prefix[2],
    const char* callsign_suffix,
    const uint32_t ip_start,
    const uint32_t ip_size,
    const uint64_t connect_time_us,
    const uint64_t who_time_us,
    const uint8_t local_rssi
) {
    std::array<uint8_t, 384u> req_packet{};
    std::array<uint8_t, 384u> who_packet{};
    size_t req_packet_size = 0u;
    size_t who_packet_size = 0u;
    if (!make_connect_req_packet(codec, callsign_prefix, callsign_suffix, ip_size, req_packet.data(), req_packet.size(), &req_packet_size)) {
        return false;
    }
    if (!make_who_packet(codec, client_id, callsign_prefix, callsign_suffix, ip_start, ip_size, who_packet.data(), who_packet.size(), &who_packet_size)) {
        return false;
    }
    npr::rf::MacRxProcessResult rx{};
    return
        engine.process_received_packet(req_packet.data(), req_packet_size, connect_time_us, false, 0u, &rx) &&
        engine.process_received_packet(who_packet.data(), who_packet_size, who_time_us, true, local_rssi, &rx);
}

bool flush_pending_connect_ack(
    npr::rf::MasterMacEngine& engine,
    const uint64_t now_us,
    const uint64_t slot_start_us,
    const uint32_t slot_budget_us
) {
    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = now_us;
    in.slot_budget = npr::rf::SlotTxTimeBudget{slot_start_us, slot_budget_us};

    npr::rf::MacSlotBurstPlanResult alloc{};
    if (!engine.plan_slot_burst_tx(in, &alloc)) {
        return false;
    }
    if (alloc.kind != npr::rf::SlotTxFrameKind::NullFrame) {
        return false;
    }

    npr::rf::MacSlotBurstTxFeedback alloc_feedback{};
    alloc_feedback.kind = alloc.kind;
    alloc_feedback.tx_success = true;
    alloc_feedback.tx_done_us = slot_start_us + 20u;
    alloc_feedback.continue_burst_after_success = alloc.continue_burst_after_success;
    if (!engine.on_slot_burst_tx_result(alloc_feedback)) {
        return false;
    }

    in.sent_in_slot = 1u;
    in.slot_top_flag = false;
    npr::rf::MacSlotBurstPlanResult ack{};
    if (!engine.plan_slot_burst_tx(in, &ack)) {
        return false;
    }
    if (ack.kind != npr::rf::SlotTxFrameKind::ConnectReq) {
        return false;
    }

    npr::rf::MacSlotBurstTxFeedback ack_feedback{};
    ack_feedback.kind = ack.kind;
    ack_feedback.tx_success = true;
    ack_feedback.tx_done_us = slot_start_us + 40u;
    ack_feedback.continue_burst_after_success = ack.continue_burst_after_success;
    return !engine.on_slot_burst_tx_result(ack_feedback);
}

bool pop_next_connect_ack_assignment(
    npr::rf::MasterMacEngine& engine,
    npr::rf::NprFrameCodec& codec,
    const uint64_t now_us,
    const uint64_t slot_start_us,
    const uint32_t slot_budget_us,
    uint8_t* const out_client_id,
    uint32_t* const out_ip_start,
    uint32_t* const out_ip_size
) {
    if (out_client_id != nullptr) {
        *out_client_id = 0u;
    }
    if (out_ip_start != nullptr) {
        *out_ip_start = 0u;
    }
    if (out_ip_size != nullptr) {
        *out_ip_size = 0u;
    }
    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = now_us;
    in.slot_budget = npr::rf::SlotTxTimeBudget{slot_start_us, slot_budget_us};

    npr::rf::MacSlotBurstPlanResult alloc{};
    if (!engine.plan_slot_burst_tx(in, &alloc) || alloc.kind != npr::rf::SlotTxFrameKind::NullFrame) {
        return false;
    }
    npr::rf::MacSlotBurstTxFeedback alloc_feedback{};
    alloc_feedback.kind = alloc.kind;
    alloc_feedback.tx_success = true;
    alloc_feedback.tx_done_us = slot_start_us + 20u;
    alloc_feedback.continue_burst_after_success = alloc.continue_burst_after_success;
    if (!engine.on_slot_burst_tx_result(alloc_feedback)) {
        return false;
    }

    in.sent_in_slot = 1u;
    in.slot_top_flag = false;
    npr::rf::MacSlotBurstPlanResult ack{};
    if (!engine.plan_slot_burst_tx(in, &ack) || ack.kind != npr::rf::SlotTxFrameKind::ConnectReq) {
        return false;
    }
    npr::rf::frames::DecodedFrame decoded{};
    npr::rf::frames::SignalingFrame signaling{};
    if (!decode_signaling_frame(codec, ack.frame.data(), ack.frame_size, &decoded, &signaling)) {
        return false;
    }
    const auto* elem = signaling.element_at(0u);
    if (elem == nullptr || elem->kind != npr::rf::frames::SignalingElementKind::ConnectAck || elem->length < 25u) {
        return false;
    }
    if (out_client_id != nullptr) {
        *out_client_id = static_cast<uint8_t>(elem->payload[0u] & npr::protocol::kClientIdMask);
    }
    if (out_ip_start != nullptr) {
        *out_ip_start =
            (static_cast<uint32_t>(elem->payload[17u]) << 24u) |
            (static_cast<uint32_t>(elem->payload[18u]) << 16u) |
            (static_cast<uint32_t>(elem->payload[19u]) << 8u) |
            static_cast<uint32_t>(elem->payload[20u]);
    }
    if (out_ip_size != nullptr) {
        *out_ip_size =
            (static_cast<uint32_t>(elem->payload[21u]) << 24u) |
            (static_cast<uint32_t>(elem->payload[22u]) << 16u) |
            (static_cast<uint32_t>(elem->payload[23u]) << 8u) |
            static_cast<uint32_t>(elem->payload[24u]);
    }

    npr::rf::MacSlotBurstTxFeedback ack_feedback{};
    ack_feedback.kind = ack.kind;
    ack_feedback.tx_success = true;
    ack_feedback.tx_done_us = slot_start_us + 40u;
    ack_feedback.continue_burst_after_success = ack.continue_burst_after_success;
    (void)engine.on_slot_burst_tx_result(ack_feedback);
    return true;
}

bool drain_next_disconnect_ack(
    npr::rf::MasterMacEngine& engine,
    const uint64_t now_us,
    const uint64_t slot_start_us,
    const uint32_t slot_budget_us
) {
    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = now_us;
    in.slot_budget = npr::rf::SlotTxTimeBudget{slot_start_us, slot_budget_us};

    npr::rf::MacSlotBurstPlanResult alloc{};
    if (!engine.plan_slot_burst_tx(in, &alloc) || alloc.kind != npr::rf::SlotTxFrameKind::NullFrame) {
        return false;
    }
    npr::rf::MacSlotBurstTxFeedback alloc_feedback{};
    alloc_feedback.kind = alloc.kind;
    alloc_feedback.tx_success = true;
    alloc_feedback.tx_done_us = slot_start_us + 20u;
    alloc_feedback.continue_burst_after_success = alloc.continue_burst_after_success;
    if (!engine.on_slot_burst_tx_result(alloc_feedback)) {
        return false;
    }

    in.sent_in_slot = 1u;
    in.slot_top_flag = false;
    npr::rf::MacSlotBurstPlanResult ack{};
    if (!engine.plan_slot_burst_tx(in, &ack) || ack.kind != npr::rf::SlotTxFrameKind::Disconnect) {
        return false;
    }
    npr::rf::MacSlotBurstTxFeedback ack_feedback{};
    ack_feedback.kind = ack.kind;
    ack_feedback.tx_success = true;
    ack_feedback.tx_done_us = slot_start_us + 40u;
    ack_feedback.continue_burst_after_success = ack.continue_burst_after_success;
    (void)engine.on_slot_burst_tx_result(ack_feedback);
    return true;
}

bool flush_pending_connect_acks(
    npr::rf::MasterMacEngine& engine,
    const unsigned count,
    const uint64_t now_us,
    const uint64_t slot_start_us,
    const uint32_t slot_budget_us
) {
    for (unsigned i = 0; i < count; ++i) {
        if (!flush_pending_connect_ack(engine, now_us + (i * 100u), slot_start_us + (i * 100u), slot_budget_us)) {
            return false;
        }
    }
    return true;
}

std::vector<uint8_t> make_ipv4_packet(const uint32_t dest_ip, const size_t total_size) {
    std::vector<uint8_t> packet(total_size, 0u);
    packet[0u] = 0x45u;
    packet[2u] = static_cast<uint8_t>((total_size >> 8u) & 0xFFu);
    packet[3u] = static_cast<uint8_t>(total_size & 0xFFu);
    packet[8u] = 64u;
    packet[9u] = 17u;
    packet[12u] = 192u;
    packet[13u] = 168u;
    packet[14u] = 0u;
    packet[15u] = 1u;
    packet[16u] = static_cast<uint8_t>((dest_ip >> 24u) & 0xFFu);
    packet[17u] = static_cast<uint8_t>((dest_ip >> 16u) & 0xFFu);
    packet[18u] = static_cast<uint8_t>((dest_ip >> 8u) & 0xFFu);
    packet[19u] = static_cast<uint8_t>(dest_ip & 0xFFu);
    for (size_t i = 20u; i < packet.size(); ++i) {
        packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }
    return packet;
}

bool make_uplink_ipv4_segment_packet(
    npr::rf::NprFrameCodec& codec,
    const uint8_t source_client_id,
    const uint8_t packet_counter,
    const uint8_t segment_counter,
    const bool last_segment,
    std::span<const uint8_t> payload,
    uint8_t* const out_packet,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (out_packet == nullptr || out_size == nullptr) {
        return false;
    }
    const npr::rf::frames::Ipv4EncodeInput in{
        .client_id = source_client_id,
        .segment_payload = payload.data(),
        .segment_payload_size = payload.size(),
        .segmenter_byte = npr::protocol::segmenter::make(packet_counter, last_segment, segment_counter),
        .top_flag = true,
        .uplink_buffer_state = 0u,
    };
    return npr::rf::frames::Ipv4Frame::encode(codec, in, out_packet, out_capacity, out_size);
}

npr::rf::MacInitParams make_master_init(
    const npr::rf::RadioProfile& profile,
    npr::rf::NprDiagnostics& diagnostics,
    npr::rf::NprFrameCodec& codec
) {
    npr::rf::MacInitParams init{};
    init.profile = &profile;
    init.diagnostics = &diagnostics;
    init.codec = &codec;
    init.callsign_prefix = {0x11u, 0x22u};
    init.callsign_suffix = "OK5VAS-RP";
    init.min_requested_ip_size = 2u;
    init.who_cadence_us = 2'000'000ull;
    init.reassembly_timeout_us = 5'000'000ull;
    init.unslotted_wake_interval_us = 500'000ull;
    init.unslotted_wake_burst_count = 2u;
    init.master_ip = 0xC0A80001u;
    init.master_subnet_mask = 0xFFFFFF00u;
    init.master_gateway = 0xC0A80001u;
    init.master_gateway_active = true;
    init.master_dns = 0x08080808u;
    init.master_dns_active = true;
    init.master_pool_start = 0xC0A80040u;
    init.master_pool_end = 0xC0A8004Fu;
    return init;
}

const npr::rf::SignalingWhoEntry* find_who_entry(
    const std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries>& entries,
    const size_t count,
    const uint8_t client_id,
    const uint8_t who_id
) {
    for (size_t i = 0u; i < count; ++i) {
        if (entries[i].client_id == client_id && entries[i].client_id == who_id) {
            return &entries[i];
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("master_mac_engine.allocates_client_and_emits_allocation_then_connect_ack") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    std::array<uint8_t, 384u> req_packet{};
    size_t req_packet_size = 0u;
    constexpr uint8_t kClientPrefix[2] = {0x33u, 0x44u};
    REQUIRE(make_connect_req_packet(codec, kClientPrefix, "OK1ABC-1", 3u, req_packet.data(), req_packet.size(), &req_packet_size));

    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 100u, true, 77u, &rx));
    CHECK_FALSE(rx.network_config_changed);

    npr::rf::MacSlotBurstPlanResult plan{};
    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 1'000u;
    in.slot_budget = npr::rf::SlotTxTimeBudget{1'000u, 500u};
    REQUIRE(engine.plan_slot_burst_tx(in, &plan));
    REQUIRE(plan.status == npr::rf::MacSlotBurstPlanStatus::FrameReady);
    REQUIRE(plan.kind == npr::rf::SlotTxFrameKind::NullFrame);
    REQUIRE(plan.continue_burst_after_success);
    REQUIRE(plan.frame_size > 90u);

    npr::rf::frames::DecodedFrame alloc_frame{};
    npr::rf::frames::TdmaAllocationFrame alloc{};
    REQUIRE(decode_allocation_frame(codec, plan.frame.data(), plan.frame_size, &alloc_frame, &alloc));
    CHECK(alloc_frame.decoded_size >= 66u);
    REQUIRE(alloc.entry_count() == 2u);

    const auto* client_entry = alloc.entry_at(0u);
    REQUIRE(client_entry != nullptr);
    CHECK(client_entry->client_id == 0x00u);
    CHECK(client_entry->slot_count == 7u);

    const auto* discovery_entry = alloc.entry_at(1u);
    REQUIRE(discovery_entry != nullptr);
    CHECK(discovery_entry->client_id == npr::protocol::kDiscoveryClientId);
    CHECK(discovery_entry->multiframe_period_code == 2u);
    CHECK(discovery_entry->multiframe_period_id == 3u);

    npr::rf::MacSlotBurstTxFeedback alloc_feedback{};
    alloc_feedback.kind = plan.kind;
    alloc_feedback.tx_success = true;
    alloc_feedback.tx_done_us = 1'050u;
    alloc_feedback.continue_burst_after_success = plan.continue_burst_after_success;
    REQUIRE(engine.on_slot_burst_tx_result(alloc_feedback));

    in.sent_in_slot = 1u;
    in.slot_top_flag = false;
    plan = {};
    REQUIRE(engine.plan_slot_burst_tx(in, &plan));
    REQUIRE(plan.status == npr::rf::MacSlotBurstPlanStatus::FrameReady);
    REQUIRE(plan.kind == npr::rf::SlotTxFrameKind::ConnectReq);

    npr::rf::frames::DecodedFrame ack_frame{};
    npr::rf::frames::SignalingFrame ack_signaling{};
    REQUIRE(decode_signaling_frame(codec, plan.frame.data(), plan.frame_size, &ack_frame, &ack_signaling));
    const auto* ack = ack_signaling.element_at(0u);
    REQUIRE(ack != nullptr);
    REQUIRE(ack->kind == npr::rf::frames::SignalingElementKind::ConnectAck);
    REQUIRE(ack->length == 59u);
    CHECK(ack->payload[0u] == 0x00u);
}

TEST_CASE("master_mac_engine.keeps_connect_reply_for_next_slotted_burst_after_unslotted_send") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    std::array<uint8_t, 384u> req_packet{};
    size_t req_packet_size = 0u;
    constexpr uint8_t kClientPrefix[2] = {0x33u, 0x44u};
    REQUIRE(make_connect_req_packet(codec, kClientPrefix, "OK1ABC-1", 2u, req_packet.data(), req_packet.size(), &req_packet_size));

    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 100u, true, 77u, &rx));

    npr::rf::MacTickPlan tick{};
    npr::rf::MacTickInput tick_in{};
    tick_in.now_us = 500u;
    tick_in.radio_rx_only = false;
    tick_in.slot_alarm_armed = false;
    tick_in.tx_prep_advance_us = 0u;
    engine.tick(tick_in, &tick);
    REQUIRE(tick.unslotted_action == npr::rf::MacUnslottedAction::SignalingReply);

    npr::rf::MacUnslottedTxPlan tx{};
    REQUIRE(engine.plan_unslotted_tx(500u, npr::rf::MacUnslottedAction::SignalingReply, &tx));
    REQUIRE(tx.frame_size > 0u);
    REQUIRE(tx.kind == npr::rf::SlotTxFrameKind::ConnectReq);
    CHECK((tx.frame[0u] & npr::protocol::tdma::kDirectionMask) == 0u);
    CHECK((tx.frame[0u] & npr::protocol::tdma::kLow5Mask) == 0u);

    npr::rf::frames::DecodedFrame ack_frame{};
    npr::rf::frames::SignalingFrame ack_signaling{};
    REQUIRE(decode_signaling_frame(codec, tx.frame.data(), tx.frame_size, &ack_frame, &ack_signaling));
    CHECK_FALSE(ack_frame.is_downlink);
    const auto* ack = ack_signaling.element_at(0u);
    REQUIRE(ack != nullptr);
    REQUIRE(ack->kind == npr::rf::frames::SignalingElementKind::ConnectAck);

    engine.on_unslotted_tx_result(npr::rf::MacUnslottedAction::SignalingReply, true, 600u);

    npr::rf::MacSlotBurstPlanResult burst{};
    npr::rf::MacSlotBurstPlanInput burst_in{};
    burst_in.slot_top_flag = true;
    burst_in.sent_in_slot = 0u;
    burst_in.now_us = 1'000u;
    burst_in.slot_budget = npr::rf::SlotTxTimeBudget{1'000u, 500u};
    REQUIRE(engine.plan_slot_burst_tx(burst_in, &burst));
    REQUIRE(burst.status == npr::rf::MacSlotBurstPlanStatus::FrameReady);
    REQUIRE(burst.kind == npr::rf::SlotTxFrameKind::NullFrame);

    burst_in.sent_in_slot = 1u;
    burst_in.slot_top_flag = false;
    burst = {};
    REQUIRE(engine.plan_slot_burst_tx(burst_in, &burst));
    REQUIRE(burst.status == npr::rf::MacSlotBurstPlanStatus::FrameReady);
    REQUIRE(burst.kind == npr::rf::SlotTxFrameKind::ConnectReq);

    npr::rf::MacSlotBurstTxFeedback ack_feedback{};
    ack_feedback.kind = burst.kind;
    ack_feedback.tx_success = true;
    ack_feedback.tx_done_us = 1'050u;
    ack_feedback.continue_burst_after_success = burst.continue_burst_after_success;
    REQUIRE_FALSE(engine.on_slot_burst_tx_result(ack_feedback));

    burst_in.sent_in_slot = 0u;
    burst = {};
    REQUIRE(engine.plan_slot_burst_tx(burst_in, &burst));
    REQUIRE(burst.status == npr::rf::MacSlotBurstPlanStatus::FrameReady);
    REQUIRE(burst.kind == npr::rf::SlotTxFrameKind::NullFrame);

    npr::rf::MacSlotBurstTxFeedback alloc_feedback{};
    alloc_feedback.kind = burst.kind;
    alloc_feedback.tx_success = true;
    alloc_feedback.tx_done_us = 2'020u;
    alloc_feedback.continue_burst_after_success = burst.continue_burst_after_success;
    REQUIRE_FALSE(engine.on_slot_burst_tx_result(alloc_feedback));

    burst_in.sent_in_slot = 1u;
    burst_in.slot_top_flag = false;
    burst = {};
    REQUIRE(engine.plan_slot_burst_tx(burst_in, &burst));
    CHECK(burst.status == npr::rf::MacSlotBurstPlanStatus::NoFrame);
}

TEST_CASE("master_mac_engine.deduplicates_pending_connect_ack_for_same_client") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    std::array<uint8_t, 384u> req_packet{};
    size_t req_packet_size = 0u;
    constexpr uint8_t kClientPrefix[2] = {0x33u, 0x44u};
    REQUIRE(make_connect_req_packet(codec, kClientPrefix, "OK1ABC-1", 2u, req_packet.data(), req_packet.size(), &req_packet_size));

    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 100u, false, 0u, &rx));
    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 200u, false, 0u, &rx));

    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 1'000u;
    in.slot_budget = npr::rf::SlotTxTimeBudget{1'000u, 500u};

    npr::rf::MacSlotBurstPlanResult first_alloc{};
    REQUIRE(engine.plan_slot_burst_tx(in, &first_alloc));
    REQUIRE(first_alloc.kind == npr::rf::SlotTxFrameKind::NullFrame);
    npr::rf::MacSlotBurstTxFeedback alloc0_feedback{};
    alloc0_feedback.kind = first_alloc.kind;
    alloc0_feedback.tx_success = true;
    alloc0_feedback.tx_done_us = 1'020u;
    alloc0_feedback.continue_burst_after_success = first_alloc.continue_burst_after_success;
    REQUIRE(engine.on_slot_burst_tx_result(alloc0_feedback));

    in.sent_in_slot = 1u;
    npr::rf::MacSlotBurstPlanResult first_ack{};
    REQUIRE(engine.plan_slot_burst_tx(in, &first_ack));
    REQUIRE(first_ack.kind == npr::rf::SlotTxFrameKind::ConnectReq);

    npr::rf::frames::DecodedFrame first_ack_frame{};
    npr::rf::frames::SignalingFrame first_ack_signaling{};
    REQUIRE(decode_signaling_frame(codec, first_ack.frame.data(), first_ack.frame_size, &first_ack_frame, &first_ack_signaling));
    const auto* ack0 = first_ack_signaling.element_at(0u);
    REQUIRE(ack0 != nullptr);
    const uint8_t assigned_client_id = ack0->payload[0u];
    const uint32_t first_ip_start =
        (static_cast<uint32_t>(ack0->payload[17u]) << 24u) |
        (static_cast<uint32_t>(ack0->payload[18u]) << 16u) |
        (static_cast<uint32_t>(ack0->payload[19u]) << 8u) |
        static_cast<uint32_t>(ack0->payload[20u]);

    npr::rf::MacSlotBurstTxFeedback ack_feedback{};
    ack_feedback.kind = first_ack.kind;
    ack_feedback.tx_success = true;
    ack_feedback.tx_done_us = 1'050u;
    ack_feedback.continue_burst_after_success = first_ack.continue_burst_after_success;
    REQUIRE_FALSE(engine.on_slot_burst_tx_result(ack_feedback));

    in.sent_in_slot = 0u;
    npr::rf::MacSlotBurstPlanResult second_alloc{};
    REQUIRE(engine.plan_slot_burst_tx(in, &second_alloc));
    REQUIRE(second_alloc.kind == npr::rf::SlotTxFrameKind::NullFrame);
    npr::rf::MacSlotBurstTxFeedback alloc1_feedback{};
    alloc1_feedback.kind = second_alloc.kind;
    alloc1_feedback.tx_success = true;
    alloc1_feedback.tx_done_us = 2'020u;
    alloc1_feedback.continue_burst_after_success = second_alloc.continue_burst_after_success;
    REQUIRE_FALSE(engine.on_slot_burst_tx_result(alloc1_feedback));

    in.sent_in_slot = 1u;
    npr::rf::MacSlotBurstPlanResult no_second_ack{};
    REQUIRE(engine.plan_slot_burst_tx(in, &no_second_ack));
    CHECK(no_second_ack.status == npr::rf::MacSlotBurstPlanStatus::NoFrame);

    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 2'100u, false, 0u, &rx));

    in.sent_in_slot = 0u;
    npr::rf::MacSlotBurstPlanResult third_alloc{};
    REQUIRE(engine.plan_slot_burst_tx(in, &third_alloc));
    REQUIRE(third_alloc.kind == npr::rf::SlotTxFrameKind::NullFrame);
    npr::rf::MacSlotBurstTxFeedback alloc2_feedback{};
    alloc2_feedback.kind = third_alloc.kind;
    alloc2_feedback.tx_success = true;
    alloc2_feedback.tx_done_us = 2'120u;
    alloc2_feedback.continue_burst_after_success = third_alloc.continue_burst_after_success;
    REQUIRE(engine.on_slot_burst_tx_result(alloc2_feedback));

    in.sent_in_slot = 1u;
    npr::rf::MacSlotBurstPlanResult reused_ack{};
    REQUIRE(engine.plan_slot_burst_tx(in, &reused_ack));
    npr::rf::frames::DecodedFrame reused_ack_frame{};
    npr::rf::frames::SignalingFrame reused_ack_signaling{};
    REQUIRE(decode_signaling_frame(codec, reused_ack.frame.data(), reused_ack.frame_size, &reused_ack_frame, &reused_ack_signaling));
    const auto* ack1 = reused_ack_signaling.element_at(0u);
    REQUIRE(ack1 != nullptr);
    CHECK(ack1->payload[0u] == assigned_client_id);
    const uint32_t second_ip_start =
        (static_cast<uint32_t>(ack1->payload[17u]) << 24u) |
        (static_cast<uint32_t>(ack1->payload[18u]) << 16u) |
        (static_cast<uint32_t>(ack1->payload[19u]) << 8u) |
        static_cast<uint32_t>(ack1->payload[20u]);
    CHECK(second_ip_start == first_ip_start);
}

TEST_CASE("master_mac_engine.disconnect_req_clears_client_and_sends_disconnect_ack_twice") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    constexpr uint8_t kClientPrefix[2] = {0x33u, 0x44u};
    REQUIRE(process_connect_and_who(engine, codec, 0x00u, kClientPrefix, "OK1ABC-1", 0xC0A80040u, 2u, 150u, 200u, 77u));
    REQUIRE(flush_pending_connect_ack(engine, 300u, 300u, 500u));

    std::array<uint8_t, 384u> packet{};
    size_t packet_size = 0u;
    npr::rf::MacRxProcessResult rx{};
    REQUIRE(make_disconnect_req_packet(codec, 0x00u, kClientPrefix, "OK1ABC-1", packet.data(), packet.size(), &packet_size));
    REQUIRE(engine.process_received_packet(packet.data(), packet_size, 500u, true, 77u, &rx));

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> entries{};
    const size_t who_count = engine.who_cache_snapshot(entries.data(), entries.size());
    CHECK(find_who_entry(entries, who_count, 0x00u, 0x00u) == nullptr);

    npr::rf::MacTickPlan tick{};
    npr::rf::MacTickInput tick_in{};
    tick_in.now_us = 600u;
    tick_in.radio_rx_only = false;
    tick_in.slot_alarm_armed = false;
    engine.tick(tick_in, &tick);
    REQUIRE(tick.unslotted_action == npr::rf::MacUnslottedAction::SignalingReply);

    npr::rf::MacUnslottedTxPlan tx{};
    REQUIRE(engine.plan_unslotted_tx(600u, npr::rf::MacUnslottedAction::SignalingReply, &tx));
    REQUIRE(tx.kind == npr::rf::SlotTxFrameKind::Disconnect);

    npr::rf::frames::DecodedFrame decoded{};
    npr::rf::frames::SignalingFrame signaling{};
    REQUIRE(decode_signaling_frame(codec, tx.frame.data(), tx.frame_size, &decoded, &signaling));
    const auto* ack = signaling.element_at(0u);
    REQUIRE(ack != nullptr);
    REQUIRE(ack->kind == npr::rf::frames::SignalingElementKind::DisconnectAck);

    engine.on_unslotted_tx_result(npr::rf::MacUnslottedAction::SignalingReply, true, 650u);

    npr::rf::MacSlotBurstPlanInput burst_in{};
    burst_in.slot_top_flag = true;
    burst_in.sent_in_slot = 0u;
    burst_in.now_us = 1'000u;
    burst_in.slot_budget = npr::rf::SlotTxTimeBudget{1'000u, 500u};
    npr::rf::MacSlotBurstPlanResult burst{};
    REQUIRE(engine.plan_slot_burst_tx(burst_in, &burst));
    REQUIRE(burst.kind == npr::rf::SlotTxFrameKind::NullFrame);

    burst_in.sent_in_slot = 1u;
    burst_in.slot_top_flag = false;
    REQUIRE(engine.plan_slot_burst_tx(burst_in, &burst));
    REQUIRE(burst.kind == npr::rf::SlotTxFrameKind::Disconnect);
}

TEST_CASE("master_mac_engine.network_config_snapshot_reports_local_master_settings") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    const auto init = make_master_init(profile, diagnostics, codec);
    REQUIRE(engine.init(init));

    npr::rf::NprNetworkConfig cfg{};
    REQUIRE(engine.network_config_snapshot(&cfg));
    CHECK(cfg.valid);
    CHECK(cfg.client_id == npr::protocol::kBroadcastClientId);
    CHECK(cfg.ip_start == init.master_ip);
    CHECK(cfg.ip_size == 0u);
    CHECK(cfg.modem_ip == init.master_ip);
    CHECK(cfg.subnet_mask == init.master_subnet_mask);
    CHECK(cfg.default_route_active == init.master_gateway_active);
    CHECK(cfg.default_route == init.master_gateway);
    CHECK(cfg.dns_active == init.master_dns_active);
    CHECK(cfg.dns_value == init.master_dns);
}

TEST_CASE("master_mac_engine.returns_connect_nack_when_pool_cannot_satisfy_request") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    auto init = make_master_init(profile, diagnostics, codec);
    init.master_pool_start = 0xC0A80040u;
    init.master_pool_end = 0xC0A80041u;
    REQUIRE(engine.init(init));
    engine.reset(0u);

    std::array<uint8_t, 384u> req_packet{};
    size_t req_packet_size = 0u;
    constexpr uint8_t kClientPrefix[2] = {0x33u, 0x44u};
    REQUIRE(make_connect_req_packet(codec, kClientPrefix, "OK1ABC-1", 4u, req_packet.data(), req_packet.size(), &req_packet_size));

    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 100u, false, 0u, &rx));

    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 1'000u;
    in.slot_budget = npr::rf::SlotTxTimeBudget{1'000u, 500u};

    npr::rf::MacSlotBurstPlanResult plan{};
    REQUIRE(engine.plan_slot_burst_tx(in, &plan));
    REQUIRE(plan.kind == npr::rf::SlotTxFrameKind::NullFrame);
    npr::rf::MacSlotBurstTxFeedback alloc_feedback{};
    alloc_feedback.kind = plan.kind;
    alloc_feedback.tx_success = true;
    alloc_feedback.tx_done_us = 1'020u;
    alloc_feedback.continue_burst_after_success = plan.continue_burst_after_success;
    REQUIRE(engine.on_slot_burst_tx_result(alloc_feedback));

    in.sent_in_slot = 1u;
    plan = {};
    REQUIRE(engine.plan_slot_burst_tx(in, &plan));
    REQUIRE(plan.kind == npr::rf::SlotTxFrameKind::ConnectReq);

    npr::rf::frames::DecodedFrame nack_frame{};
    npr::rf::frames::SignalingFrame nack_signaling{};
    REQUIRE(decode_signaling_frame(codec, plan.frame.data(), plan.frame_size, &nack_frame, &nack_signaling));
    const auto* nack = nack_signaling.element_at(0u);
    REQUIRE(nack != nullptr);
    REQUIRE(nack->kind == npr::rf::frames::SignalingElementKind::ConnectNack);
    CHECK(nack->payload[16u] == npr::protocol::nack_reason::kNotEnoughIps);
}

TEST_CASE("master_mac_engine.ignores_unregistered_client_who_in_shared_cache") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(123u);

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> snapshot{};
    size_t count = engine.who_cache_snapshot(snapshot.data(), snapshot.size());
    const auto* master_entry = find_who_entry(snapshot, count, npr::protocol::kBroadcastClientId, npr::protocol::kBroadcastClientId);
    REQUIRE(master_entry != nullptr);
    CHECK(master_entry->ip_start == 0xC0A80001u);

    std::array<uint8_t, 384u> who_packet{};
    size_t who_packet_size = 0u;
    constexpr uint8_t kClientPrefix[2] = {0x33u, 0x44u};
    REQUIRE(make_who_packet(codec, 0x03u, kClientPrefix, "OK1ABC-1", 0xC0A80044u, 2u, who_packet.data(), who_packet.size(), &who_packet_size));

    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(who_packet.data(), who_packet_size, 1'000u, false, 0u, &rx));
    REQUIRE(engine.process_received_packet(who_packet.data(), who_packet_size, 1'100u, true, 66u, &rx));

    snapshot = {};
    count = engine.who_cache_snapshot(snapshot.data(), snapshot.size());
    CHECK(find_who_entry(snapshot, count, 0x03u, 0x03u) == nullptr);
    REQUIRE(count == 1u);
}

TEST_CASE("master_mac_engine.exposes_provisional_client_entry_after_connect_request") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(123u);

    std::array<uint8_t, 384u> req_packet{};
    size_t req_packet_size = 0u;
    constexpr uint8_t kClientPrefix[2] = {0x33u, 0x44u};
    REQUIRE(make_connect_req_packet(codec, kClientPrefix, "OK1ABC-1", 3u, req_packet.data(), req_packet.size(), &req_packet_size));

    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 1'000u, false, 0u, &rx));

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> snapshot{};
    const size_t count = engine.who_cache_snapshot(snapshot.data(), snapshot.size());
    const auto* client_entry = find_who_entry(snapshot, count, 0x00u, 0x00u);
    REQUIRE(client_entry != nullptr);
    CHECK(std::strcmp(client_entry->callsign, "OK1ABC-1") == 0);
    CHECK(client_entry->ip_start == 0xC0A80040u);
    CHECK(client_entry->ip_size == 3u);
    CHECK_FALSE(client_entry->rssi_local_valid);
}

TEST_CASE("master_mac_engine.self_who_does_not_create_client_session_without_connect_request") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(123u);

    std::array<uint8_t, 384u> who_packet{};
    size_t who_packet_size = 0u;
    constexpr uint8_t kClientPrefix[2] = {0x33u, 0x44u};
    REQUIRE(make_who_packet(codec, 0x03u, kClientPrefix, "OK1ABC-1", 0xC0A80044u, 2u, who_packet.data(), who_packet.size(), &who_packet_size));

    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(who_packet.data(), who_packet_size, 1'000u, true, 70u, &rx));

    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 1'500u;
    in.slot_budget = npr::rf::SlotTxTimeBudget{1'500u, 500u};

    npr::rf::MacSlotBurstPlanResult plan{};
    REQUIRE(engine.plan_slot_burst_tx(in, &plan));
    REQUIRE(plan.status == npr::rf::MacSlotBurstPlanStatus::FrameReady);
    REQUIRE(plan.kind == npr::rf::SlotTxFrameKind::NullFrame);

    npr::rf::frames::DecodedFrame alloc_frame{};
    npr::rf::frames::TdmaAllocationFrame alloc{};
    REQUIRE(decode_allocation_frame(codec, plan.frame.data(), plan.frame_size, &alloc_frame, &alloc));
    REQUIRE(alloc.entry_count() == 1u);
    const auto* discovery = alloc.entry_at(0u);
    REQUIRE(discovery != nullptr);
    CHECK(discovery->client_id == npr::protocol::kDiscoveryClientId);
}

TEST_CASE("master_mac_engine.reconnect_after_overheard_who_keeps_single_registered_neighbor_entry") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(123u);

    std::array<uint8_t, 384u> who_packet{};
    size_t who_packet_size = 0u;
    constexpr uint8_t kClientPrefix[2] = {0x33u, 0x44u};
    REQUIRE(make_who_packet(codec, 0x03u, kClientPrefix, "OK1ABC-1", 0xC0A80044u, 2u, who_packet.data(), who_packet.size(), &who_packet_size));

    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(who_packet.data(), who_packet_size, 1'000u, true, 66u, &rx));

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> snapshot{};
    size_t count = engine.who_cache_snapshot(snapshot.data(), snapshot.size());
    CHECK(find_who_entry(snapshot, count, 0x03u, 0x03u) == nullptr);

    REQUIRE(process_connect_and_who(engine, codec, 0x00u, kClientPrefix, "OK1ABC-1", 0xC0A80040u, 2u, 1'500u, 1'700u, 72u));

    snapshot = {};
    count = engine.who_cache_snapshot(snapshot.data(), snapshot.size());
    REQUIRE(find_who_entry(snapshot, count, 0x03u, 0x03u) == nullptr);
    const auto* client_entry = find_who_entry(snapshot, count, 0x00u, 0x00u);
    REQUIRE(client_entry != nullptr);
    CHECK(client_entry->ip_start == 0xC0A80040u);
    CHECK(client_entry->rssi_local_valid);
    CHECK(client_entry->rssi_local == 72u);
}

TEST_CASE("master_mac_engine.pool_master_keeps_ip_for_registered_client_and_reuses_after_disconnect") {
    // Regression coverage for pool-backed master allocation:
    // 1) reconnect must keep the same client ID/IP assignment
    // 2) disconnect must release assignment for reuse
    // 3) active-source refresh with rewritten callsign field must not create a duplicate client
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};

    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    prf::net::pool::cfg::PoolConfigSection pool3(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool3")));
    REQUIRE(pool3.valid());
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolIpStart>(0xC0A82B1Fu));      // 192.168.43.31 (master)
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolIpSize>(3u));                 // only one client block of /2 left
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolGatewayActive>(true));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolGateway>(0xC0A82B01u));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolDnsActive>(false));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolDnsServer>(0u));

    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool3}};
    prf::net::pool::Ipv4PoolManager pool_manager;
    REQUIRE(pool_manager.init(pools));

    npr::rf::MasterMacEngine engine{};
    auto init = make_master_init(profile, diagnostics, codec);
    init.master_ip = 0xC0A82B1Fu;
    init.master_subnet_mask = 0xFFFFFF00u;
    init.master_gateway = 0xC0A82B01u;
    init.master_gateway_active = true;
    init.master_dns = 0u;
    init.master_dns_active = false;
    init.master_pool_start = 0xC0A82B1Fu;
    init.master_pool_end = 0xC0A82B21u;
    init.pool_manager = &pool_manager;
    init.master_pool_name = "pool3";
    REQUIRE(engine.init(init));
    engine.reset(0u);

    constexpr uint8_t kPrefixA[2] = {0x33u, 0x44u};
    std::array<uint8_t, 384u> req_packet{};
    size_t req_packet_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixA, "OK1ABC-1", 2u, req_packet.data(), req_packet.size(), &req_packet_size));
    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 100u, false, 0u, &rx));

    uint8_t first_id = 0u;
    uint32_t first_ip = 0u;
    uint32_t first_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(engine, codec, 1'000u, 1'000u, 600u, &first_id, &first_ip, &first_size));
    CHECK(first_id == 0x00u);
    CHECK(first_ip == 0xC0A82B20u);
    CHECK(first_size == 2u);

    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 2'000u, false, 0u, &rx));
    uint8_t refresh_id = 0u;
    uint32_t refresh_ip = 0u;
    uint32_t refresh_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(engine, codec, 3'000u, 3'000u, 600u, &refresh_id, &refresh_ip, &refresh_size));
    CHECK(refresh_id == first_id);
    CHECK(refresh_ip == first_ip);
    CHECK(refresh_size == first_size);

    // Corrupted/rewritten callsign field from the same active source id must
    // not create a new identity or reassign IP.
    std::array<uint8_t, 384u> req_packet_corrupt{};
    size_t req_packet_corrupt_size = 0u;
    REQUIRE(make_connect_req_packet_with_client_id(
        codec,
        first_id,
        kPrefixA,
        "O[1ABC-1",
        2u,
        req_packet_corrupt.data(),
        req_packet_corrupt.size(),
        &req_packet_corrupt_size
    ));
    REQUIRE(engine.process_received_packet(req_packet_corrupt.data(), req_packet_corrupt_size, 3'500u, false, 0u, &rx));
    uint8_t corrupt_refresh_id = 0u;
    uint32_t corrupt_refresh_ip = 0u;
    uint32_t corrupt_refresh_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(
        engine,
        codec,
        3'800u,
        3'800u,
        600u,
        &corrupt_refresh_id,
        &corrupt_refresh_ip,
        &corrupt_refresh_size
    ));
    CHECK(corrupt_refresh_id == first_id);
    CHECK(corrupt_refresh_ip == first_ip);
    CHECK(corrupt_refresh_size == first_size);

    std::array<uint8_t, 384u> disconnect_packet{};
    size_t disconnect_size = 0u;
    REQUIRE(make_disconnect_req_packet(codec, first_id, kPrefixA, "OK1ABC-1", disconnect_packet.data(), disconnect_packet.size(), &disconnect_size));
    REQUIRE(engine.process_received_packet(disconnect_packet.data(), disconnect_size, 4'000u, false, 0u, &rx));
    REQUIRE(drain_next_disconnect_ack(engine, 4'300u, 4'300u, 600u));

    constexpr uint8_t kPrefixB[2] = {0x55u, 0x66u};
    std::array<uint8_t, 384u> req_packet_b{};
    size_t req_packet_b_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixB, "OK1ABC-2", 2u, req_packet_b.data(), req_packet_b.size(), &req_packet_b_size));
    REQUIRE(engine.process_received_packet(req_packet_b.data(), req_packet_b_size, 5'000u, false, 0u, &rx));

    uint8_t second_id = 0u;
    uint32_t second_ip = 0u;
    uint32_t second_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(engine, codec, 6'000u, 6'000u, 600u, &second_id, &second_ip, &second_size));
    CHECK(second_id == 0x00u);
    CHECK(second_ip == first_ip);
    CHECK(second_size == first_size);

    std::filesystem::remove_all(root);
}

TEST_CASE("master_mac_engine.pool_master_reallocates_registered_client_when_requested_size_changes") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};

    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    prf::net::pool::cfg::PoolConfigSection pool3(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool3")));
    REQUIRE(pool3.valid());
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolIpStart>(0xC0A82B1Fu));  // 192.168.43.31 (master)
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolIpSize>(9u));             // .31..39
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolGatewayActive>(true));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolGateway>(0xC0A82B01u));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolDnsActive>(false));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolDnsServer>(0u));

    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool3}};
    prf::net::pool::Ipv4PoolManager pool_manager;
    REQUIRE(pool_manager.init(pools));

    npr::rf::MasterMacEngine engine{};
    auto init = make_master_init(profile, diagnostics, codec);
    init.master_ip = 0xC0A82B1Fu;
    init.master_subnet_mask = 0xFFFFFF00u;
    init.master_gateway = 0xC0A82B01u;
    init.master_gateway_active = true;
    init.master_dns = 0u;
    init.master_dns_active = false;
    init.master_pool_start = 0xC0A82B1Fu;
    init.master_pool_end = 0xC0A82B27u;
    init.pool_manager = &pool_manager;
    init.master_pool_name = "pool3";
    REQUIRE(engine.init(init));
    engine.reset(0u);

    // Client A: initial request /2.
    constexpr uint8_t kPrefixA[2] = {0x33u, 0x44u};
    std::array<uint8_t, 384u> req_packet_a{};
    size_t req_packet_a_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixA, "OK1ABC-1", 2u, req_packet_a.data(), req_packet_a.size(), &req_packet_a_size));
    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet_a.data(), req_packet_a_size, 100u, false, 0u, &rx));
    uint8_t client_a_id = 0u;
    uint32_t client_a_ip = 0u;
    uint32_t client_a_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(engine, codec, 1'000u, 1'000u, 600u, &client_a_id, &client_a_ip, &client_a_size));
    CHECK(client_a_size == 2u);

    // Client B occupies the adjacent /2, forcing A to move when expanding to /4.
    constexpr uint8_t kPrefixB[2] = {0x55u, 0x66u};
    std::array<uint8_t, 384u> req_packet_b{};
    size_t req_packet_b_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixB, "OK1ABC-2", 2u, req_packet_b.data(), req_packet_b.size(), &req_packet_b_size));
    REQUIRE(engine.process_received_packet(req_packet_b.data(), req_packet_b_size, 2'000u, false, 0u, &rx));
    uint8_t client_b_id = 0u;
    uint32_t client_b_ip = 0u;
    uint32_t client_b_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(engine, codec, 3'000u, 3'000u, 600u, &client_b_id, &client_b_ip, &client_b_size));
    CHECK(client_b_size == 2u);

    // Client A restarts and asks for larger block: /4.
    std::array<uint8_t, 384u> req_packet_a_grow{};
    size_t req_packet_a_grow_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixA, "OK1ABC-1", 4u, req_packet_a_grow.data(), req_packet_a_grow.size(), &req_packet_a_grow_size));
    REQUIRE(engine.process_received_packet(req_packet_a_grow.data(), req_packet_a_grow_size, 4'000u, false, 0u, &rx));
    uint8_t client_a_new_id = 0u;
    uint32_t client_a_new_ip = 0u;
    uint32_t client_a_new_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(engine, codec, 5'000u, 5'000u, 600u, &client_a_new_id, &client_a_new_ip, &client_a_new_size));
    CHECK(client_a_new_id == client_a_id);
    CHECK(client_a_new_size == 4u);
    CHECK(client_a_new_ip != 0u);
    CHECK(client_a_new_ip != client_a_ip);

    std::filesystem::remove_all(root);
}

TEST_CASE("master_mac_engine.pool_master_rejects_registered_client_resize_when_capacity_is_unavailable") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};

    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    prf::net::pool::cfg::PoolConfigSection pool3(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool3")));
    REQUIRE(pool3.valid());
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolIpStart>(0xC0A82B1Fu));  // 192.168.43.31 (master)
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolIpSize>(6u));             // .31..36
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolGatewayActive>(true));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolGateway>(0xC0A82B01u));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolDnsActive>(false));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolDnsServer>(0u));

    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool3}};
    prf::net::pool::Ipv4PoolManager pool_manager;
    REQUIRE(pool_manager.init(pools));

    npr::rf::MasterMacEngine engine{};
    auto init = make_master_init(profile, diagnostics, codec);
    init.master_ip = 0xC0A82B1Fu;
    init.master_subnet_mask = 0xFFFFFF00u;
    init.master_gateway = 0xC0A82B01u;
    init.master_gateway_active = true;
    init.master_dns = 0u;
    init.master_dns_active = false;
    init.master_pool_start = 0xC0A82B1Fu;
    init.master_pool_end = 0xC0A82B24u;
    init.pool_manager = &pool_manager;
    init.master_pool_name = "pool3";
    REQUIRE(engine.init(init));
    engine.reset(0u);

    constexpr uint8_t kPrefixA[2] = {0x33u, 0x44u};
    std::array<uint8_t, 384u> req_packet_a{};
    size_t req_packet_a_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixA, "OK1ABC-1", 2u, req_packet_a.data(), req_packet_a.size(), &req_packet_a_size));
    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet_a.data(), req_packet_a_size, 100u, false, 0u, &rx));

    uint8_t client_a_id = 0u;
    uint32_t client_a_ip = 0u;
    uint32_t client_a_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(engine, codec, 1'000u, 1'000u, 600u, &client_a_id, &client_a_ip, &client_a_size));
    CHECK(client_a_size == 2u);

    constexpr uint8_t kPrefixB[2] = {0x55u, 0x66u};
    std::array<uint8_t, 384u> req_packet_b{};
    size_t req_packet_b_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixB, "OK1ABC-2", 2u, req_packet_b.data(), req_packet_b.size(), &req_packet_b_size));
    REQUIRE(engine.process_received_packet(req_packet_b.data(), req_packet_b_size, 2'000u, false, 0u, &rx));
    uint8_t client_b_id = 0u;
    uint32_t client_b_ip = 0u;
    uint32_t client_b_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(engine, codec, 3'000u, 3'000u, 600u, &client_b_id, &client_b_ip, &client_b_size));
    CHECK(client_b_size == 2u);

    // Client A restart + growth request cannot be satisfied in this pool.
    std::array<uint8_t, 384u> req_packet_a_grow{};
    size_t req_packet_a_grow_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixA, "OK1ABC-1", 4u, req_packet_a_grow.data(), req_packet_a_grow.size(), &req_packet_a_grow_size));
    REQUIRE(engine.process_received_packet(req_packet_a_grow.data(), req_packet_a_grow_size, 4'000u, false, 0u, &rx));

    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 5'000u;
    in.slot_budget = npr::rf::SlotTxTimeBudget{5'000u, 600u};

    npr::rf::MacSlotBurstPlanResult alloc{};
    REQUIRE(engine.plan_slot_burst_tx(in, &alloc));
    REQUIRE(alloc.kind == npr::rf::SlotTxFrameKind::NullFrame);
    npr::rf::MacSlotBurstTxFeedback alloc_feedback{};
    alloc_feedback.kind = alloc.kind;
    alloc_feedback.tx_success = true;
    alloc_feedback.tx_done_us = 5'020u;
    alloc_feedback.continue_burst_after_success = alloc.continue_burst_after_success;
    REQUIRE(engine.on_slot_burst_tx_result(alloc_feedback));

    in.slot_top_flag = false;
    in.sent_in_slot = 1u;
    npr::rf::MacSlotBurstPlanResult nack_plan{};
    REQUIRE(engine.plan_slot_burst_tx(in, &nack_plan));
    REQUIRE(nack_plan.kind == npr::rf::SlotTxFrameKind::ConnectReq);

    npr::rf::frames::DecodedFrame decoded{};
    npr::rf::frames::SignalingFrame signaling{};
    REQUIRE(decode_signaling_frame(codec, nack_plan.frame.data(), nack_plan.frame_size, &decoded, &signaling));
    const auto* nack = signaling.element_at(0u);
    REQUIRE(nack != nullptr);
    REQUIRE(nack->kind == npr::rf::frames::SignalingElementKind::ConnectNack);
    CHECK(nack->payload[16u] == npr::protocol::nack_reason::kNotEnoughIps);
    npr::rf::MacSlotBurstTxFeedback nack_feedback{};
    nack_feedback.kind = nack_plan.kind;
    nack_feedback.tx_success = true;
    nack_feedback.tx_done_us = 5'040u;
    nack_feedback.continue_burst_after_success = nack_plan.continue_burst_after_success;
    (void)engine.on_slot_burst_tx_result(nack_feedback);

    // Existing assignment must remain usable after failed resize request.
    std::array<uint8_t, 384u> req_packet_a_same{};
    size_t req_packet_a_same_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixA, "OK1ABC-1", 2u, req_packet_a_same.data(), req_packet_a_same.size(), &req_packet_a_same_size));
    REQUIRE(engine.process_received_packet(req_packet_a_same.data(), req_packet_a_same_size, 6'000u, false, 0u, &rx));
    npr::rf::MacSlotBurstPlanInput ack_in{};
    ack_in.slot_top_flag = true;
    ack_in.sent_in_slot = 0u;
    ack_in.now_us = 7'000u;
    ack_in.slot_budget = npr::rf::SlotTxTimeBudget{7'000u, 600u};

    npr::rf::MacSlotBurstPlanResult ack_plan{};
    REQUIRE(engine.plan_slot_burst_tx(ack_in, &ack_plan));
    if (ack_plan.kind == npr::rf::SlotTxFrameKind::NullFrame) {
        npr::rf::MacSlotBurstTxFeedback alloc_feedback_2{};
        alloc_feedback_2.kind = ack_plan.kind;
        alloc_feedback_2.tx_success = true;
        alloc_feedback_2.tx_done_us = 7'020u;
        alloc_feedback_2.continue_burst_after_success = ack_plan.continue_burst_after_success;
        REQUIRE(engine.on_slot_burst_tx_result(alloc_feedback_2));
        ack_in.slot_top_flag = false;
        ack_in.sent_in_slot = 1u;
        REQUIRE(engine.plan_slot_burst_tx(ack_in, &ack_plan));
    }
    REQUIRE(ack_plan.kind == npr::rf::SlotTxFrameKind::ConnectReq);
    npr::rf::frames::DecodedFrame ack_decoded{};
    npr::rf::frames::SignalingFrame ack_signaling{};
    REQUIRE(decode_signaling_frame(codec, ack_plan.frame.data(), ack_plan.frame_size, &ack_decoded, &ack_signaling));
    const auto* ack_elem = ack_signaling.element_at(0u);
    REQUIRE(ack_elem != nullptr);
    REQUIRE(ack_elem->kind == npr::rf::frames::SignalingElementKind::ConnectAck);
    const uint8_t client_a_same_id = static_cast<uint8_t>(ack_elem->payload[0u] & npr::protocol::kClientIdMask);
    const uint32_t client_a_same_ip =
        (static_cast<uint32_t>(ack_elem->payload[17u]) << 24u) |
        (static_cast<uint32_t>(ack_elem->payload[18u]) << 16u) |
        (static_cast<uint32_t>(ack_elem->payload[19u]) << 8u) |
        static_cast<uint32_t>(ack_elem->payload[20u]);
    const uint32_t client_a_same_size =
        (static_cast<uint32_t>(ack_elem->payload[21u]) << 24u) |
        (static_cast<uint32_t>(ack_elem->payload[22u]) << 16u) |
        (static_cast<uint32_t>(ack_elem->payload[23u]) << 8u) |
        static_cast<uint32_t>(ack_elem->payload[24u]);
    CHECK(client_a_same_id == client_a_id);
    CHECK(client_a_same_ip == client_a_ip);
    CHECK(client_a_same_size == client_a_size);

    std::filesystem::remove_all(root);
}

TEST_CASE("master_mac_engine.pool_master_releases_stale_client_allocation_after_timeout") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};

    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    prf::net::pool::cfg::PoolConfigSection pool3(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool3")));
    REQUIRE(pool3.valid());
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolIpStart>(0xC0A82B1Fu));  // 192.168.43.31 (master)
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolIpSize>(3u));             // only one /2 client block
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolGatewayActive>(true));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolGateway>(0xC0A82B01u));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolDnsActive>(false));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolDnsServer>(0u));

    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool3}};
    prf::net::pool::Ipv4PoolManager pool_manager;
    REQUIRE(pool_manager.init(pools));

    npr::rf::MasterMacEngine engine{};
    auto init = make_master_init(profile, diagnostics, codec);
    init.master_ip = 0xC0A82B1Fu;
    init.master_subnet_mask = 0xFFFFFF00u;
    init.master_gateway = 0xC0A82B01u;
    init.master_gateway_active = true;
    init.master_dns = 0u;
    init.master_dns_active = false;
    init.master_pool_start = 0xC0A82B1Fu;
    init.master_pool_end = 0xC0A82B21u;
    init.pool_manager = &pool_manager;
    init.master_pool_name = "pool3";
    REQUIRE(engine.init(init));
    engine.reset(0u);

    constexpr uint8_t kPrefixA[2] = {0x33u, 0x44u};
    std::array<uint8_t, 384u> req_packet_a{};
    size_t req_packet_a_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixA, "OK1ABC-1", 2u, req_packet_a.data(), req_packet_a.size(), &req_packet_a_size));
    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet_a.data(), req_packet_a_size, 100u, false, 0u, &rx));

    uint8_t client_a_id = 0u;
    uint32_t client_a_ip = 0u;
    uint32_t client_a_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(engine, codec, 1'000u, 1'000u, 600u, &client_a_id, &client_a_ip, &client_a_size));
    CHECK(client_a_id == 0x00u);
    CHECK(client_a_size == 2u);

    // Wait beyond 5-minute stale timeout and run periodic tick.
    npr::rf::MacTickPlan tick{};
    npr::rf::MacTickInput tick_in{};
    tick_in.now_us = 300'000'200u;
    tick_in.radio_rx_only = false;
    tick_in.slot_alarm_armed = false;
    tick_in.tx_prep_advance_us = 0u;
    engine.tick(tick_in, &tick);

    // New client should get the same /2 block, proving stale allocation was released.
    constexpr uint8_t kPrefixB[2] = {0x55u, 0x66u};
    std::array<uint8_t, 384u> req_packet_b{};
    size_t req_packet_b_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixB, "OK1ABC-2", 2u, req_packet_b.data(), req_packet_b.size(), &req_packet_b_size));
    REQUIRE(engine.process_received_packet(req_packet_b.data(), req_packet_b_size, 301'000'000u, false, 0u, &rx));

    uint8_t client_b_id = 0u;
    uint32_t client_b_ip = 0u;
    uint32_t client_b_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(engine, codec, 301'001'000u, 301'001'000u, 600u, &client_b_id, &client_b_ip, &client_b_size));
    CHECK(client_b_id == 0x00u);
    CHECK(client_b_ip == client_a_ip);
    CHECK(client_b_size == client_a_size);

    std::filesystem::remove_all(root);
}

TEST_CASE("master_mac_engine.copies_master_pool_name_from_init_params") {
    // Regression guard for pool-name lifetime bug:
    // - runtime passed master_pool_name as a transient C-string buffer
    // - master engine used it after caller storage changed
    // - pool lookups then failed with corrupted section name and clients were dropped
    //
    // This test mutates caller-owned storage after init and verifies master still
    // allocates from the originally selected pool section.
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};

    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    prf::net::pool::cfg::PoolConfigSection pool3(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool3")));
    REQUIRE(pool3.valid());
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolIpStart>(0xC0A82B1Fu));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolIpSize>(8u));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolGatewayActive>(true));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolGateway>(0xC0A82B01u));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolDnsActive>(false));
    REQUIRE(pool3.set<prf::net::pool::cfg::PoolDnsServer>(0u));

    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool3}};
    prf::net::pool::Ipv4PoolManager pool_manager;
    REQUIRE(pool_manager.init(pools));

    npr::rf::MasterMacEngine engine{};
    auto init = make_master_init(profile, diagnostics, codec);
    init.master_ip = 0xC0A82B1Fu;
    init.master_subnet_mask = 0xFFFFFF00u;
    init.master_gateway = 0xC0A82B01u;
    init.master_gateway_active = true;
    init.master_dns = 0u;
    init.master_dns_active = false;
    init.master_pool_start = 0xC0A82B1Fu;
    init.master_pool_end = 0xC0A82B26u;
    init.pool_manager = &pool_manager;
    char pool_name[] = "pool3";
    init.master_pool_name = pool_name;
    REQUIRE(engine.init(init));
    engine.reset(0u);

    // Simulate caller-owned storage being reused after init.
    std::strncpy(pool_name, "BAD__", sizeof(pool_name));

    constexpr uint8_t kPrefixA[2] = {0x33u, 0x44u};
    std::array<uint8_t, 384u> req_packet{};
    size_t req_packet_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefixA, "OK1ABC-1", 2u, req_packet.data(), req_packet.size(), &req_packet_size));
    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 100u, false, 0u, &rx));

    uint8_t client_id = 0u;
    uint32_t ip_start = 0u;
    uint32_t ip_size = 0u;
    REQUIRE(pop_next_connect_ack_assignment(engine, codec, 1'000u, 1'000u, 600u, &client_id, &ip_start, &ip_size));
    CHECK(client_id == 0x00u);
    CHECK(ip_start == 0xC0A82B20u);
    CHECK(ip_size == 2u);

    std::filesystem::remove_all(root);
}

TEST_CASE("master_mac_engine.measures_ta_from_uplink_top_and_shifts_following_allocation") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    std::array<uint8_t, 384u> req_packet{};
    std::array<uint8_t, 384u> who_packet{};
    size_t req_packet_size = 0u;
    size_t who_packet_size = 0u;
    constexpr uint8_t kClientPrefix[2] = {0x33u, 0x44u};
    constexpr uint8_t kClientId = 0x00u;
    REQUIRE(make_connect_req_packet(codec, kClientPrefix, "OK1ABC-1", 2u, req_packet.data(), req_packet.size(), &req_packet_size));
    REQUIRE(make_who_packet(codec, kClientId, kClientPrefix, "OK1ABC-1", 0xC0A80040u, 2u, who_packet.data(), who_packet.size(), &who_packet_size));

    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 50u, false, 0u, &rx));
    REQUIRE(engine.process_received_packet(who_packet.data(), who_packet_size, 100u, false, 0u, &rx));

    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 1'000u;
    in.slot_budget = npr::rf::SlotTxTimeBudget{1'000u, 500u};

    npr::rf::MacSlotBurstPlanResult first_alloc{};
    REQUIRE(engine.plan_slot_burst_tx(in, &first_alloc));
    REQUIRE(first_alloc.kind == npr::rf::SlotTxFrameKind::NullFrame);

    npr::rf::frames::DecodedFrame first_alloc_frame{};
    npr::rf::frames::TdmaAllocationFrame first_alloc_decoded{};
    REQUIRE(decode_allocation_frame(codec, first_alloc.frame.data(), first_alloc.frame_size, &first_alloc_frame, &first_alloc_decoded));
    const auto* first_client_entry = first_alloc_decoded.entry_at(0u);
    REQUIRE(first_client_entry != nullptr);
    const uint32_t first_offset_us = first_client_entry->offset_us;

    npr::rf::MacSlotBurstTxFeedback alloc_feedback{};
    alloc_feedback.kind = first_alloc.kind;
    alloc_feedback.tx_success = true;
    alloc_feedback.tx_done_us = 1'020u;
    alloc_feedback.slot_budget = in.slot_budget;
    alloc_feedback.continue_burst_after_success = first_alloc.continue_burst_after_success;
    REQUIRE(engine.on_slot_burst_tx_result(alloc_feedback));

    const int16_t kMeasuredTaUs = 120;
    const uint32_t compensation_us = (who_packet_size < 114u) ? static_cast<uint32_t>((114u - who_packet_size) * 85u / 100u) : 0u;
    const uint64_t packet_time_us =
        in.slot_budget.slot_start_us +
        static_cast<uint64_t>(first_offset_us) +
        static_cast<uint64_t>(kMeasuredTaUs - static_cast<int16_t>(compensation_us));
    REQUIRE(engine.process_received_packet(who_packet.data(), who_packet_size, packet_time_us, true, 80u, &rx));

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> snapshot{};
    const size_t count = engine.who_cache_snapshot(snapshot.data(), snapshot.size());
    const auto* client_entry = find_who_entry(snapshot, count, kClientId, kClientId);
    REQUIRE(client_entry != nullptr);
    REQUIRE(client_entry->ta_valid);
    CHECK(client_entry->timing_advance == kMeasuredTaUs);

    in.now_us = 2'000u;
    npr::rf::MacSlotBurstPlanResult second_alloc{};
    REQUIRE(engine.plan_slot_burst_tx(in, &second_alloc));
    REQUIRE(second_alloc.kind == npr::rf::SlotTxFrameKind::NullFrame);

    npr::rf::frames::DecodedFrame second_alloc_frame{};
    npr::rf::frames::TdmaAllocationFrame second_alloc_decoded{};
    REQUIRE(decode_allocation_frame(codec, second_alloc.frame.data(), second_alloc.frame_size, &second_alloc_frame, &second_alloc_decoded));
    const auto* second_client_entry = second_alloc_decoded.entry_at(0u);
    REQUIRE(second_client_entry != nullptr);
    CHECK(second_client_entry->offset_us == (first_offset_us - static_cast<uint32_t>(kMeasuredTaUs)));
}

TEST_CASE("master_mac_engine.unslotted_who_includes_master_and_active_clients") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    constexpr uint8_t kPrefix0[2] = {0x33u, 0x44u};
    constexpr uint8_t kPrefix1[2] = {0x55u, 0x66u};
    REQUIRE(process_connect_and_who(engine, codec, 0x00u, kPrefix0, "OK5VAS-10", 0xC0A8004Bu, 2u, 80u, 100u, 70u));
    REQUIRE(process_connect_and_who(engine, codec, 0x01u, kPrefix1, "OK5VAS-20", 0xC0A80041u, 10u, 90u, 120u, 71u));
    REQUIRE(flush_pending_connect_acks(engine, 2u, 1'000u, 1'000u, 1'000u));

    npr::rf::MacTickPlan tick{};
    npr::rf::MacTickInput tick_in{};
    tick_in.now_us = 2'000'100u;
    tick_in.radio_rx_only = false;
    tick_in.slot_alarm_armed = false;
    tick_in.tx_prep_advance_us = 0u;
    engine.tick(tick_in, &tick);
    REQUIRE(tick.unslotted_action == npr::rf::MacUnslottedAction::WhoBroadcast);

    npr::rf::MacUnslottedTxPlan who_plan{};
    REQUIRE(engine.plan_unslotted_tx(2'000'100u, npr::rf::MacUnslottedAction::WhoBroadcast, &who_plan));
    REQUIRE(who_plan.kind == npr::rf::SlotTxFrameKind::Who);
    REQUIRE(who_plan.frame_size > 0u);
    CHECK((who_plan.frame[0u] & npr::protocol::tdma::kDirectionMask) == 0u);
    CHECK((who_plan.frame[0u] & npr::protocol::tdma::kLow5Mask) == 0u);

    npr::rf::frames::DecodedFrame who_frame{};
    npr::rf::frames::SignalingFrame signaling{};
    REQUIRE(decode_signaling_frame(codec, who_plan.frame.data(), who_plan.frame_size, &who_frame, &signaling));
    CHECK_FALSE(who_frame.is_downlink);
    REQUIRE(signaling.element_count() == 4u);
    const auto* e0 = signaling.element_at(0u);
    const auto* e1 = signaling.element_at(1u);
    const auto* e2 = signaling.element_at(2u);
    REQUIRE(e0 != nullptr);
    REQUIRE(e1 != nullptr);
    REQUIRE(e2 != nullptr);
    CHECK(e0->kind == npr::rf::frames::SignalingElementKind::Who);
    CHECK(e0->who_valid);
    CHECK(e0->who.who_id == npr::protocol::kBroadcastClientId);
    CHECK(e1->kind == npr::rf::frames::SignalingElementKind::Who);
    CHECK(e1->who_valid);
    CHECK(e1->who.who_id == 0x00u);
    CHECK(e2->kind == npr::rf::frames::SignalingElementKind::Who);
    CHECK(e2->who_valid);
    CHECK(e2->who.who_id == 0x01u);

    engine.on_unslotted_tx_result(npr::rf::MacUnslottedAction::WhoBroadcast, true, 2'000'200u);

    tick = {};
    tick_in.now_us = 2'000'250u;
    engine.tick(tick_in, &tick);
    CHECK(tick.unslotted_action == npr::rf::MacUnslottedAction::None);

    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 2'000'250u;
    in.slot_budget = npr::rf::SlotTxTimeBudget{2'000'250u, 1'000u};

    npr::rf::MacSlotBurstPlanResult alloc_plan{};
    REQUIRE(engine.plan_slot_burst_tx(in, &alloc_plan));
    REQUIRE(alloc_plan.kind == npr::rf::SlotTxFrameKind::NullFrame);

    npr::rf::MacSlotBurstTxFeedback alloc_feedback{};
    alloc_feedback.kind = alloc_plan.kind;
    alloc_feedback.tx_success = true;
    alloc_feedback.tx_done_us = 2'000'260u;
    alloc_feedback.continue_burst_after_success = alloc_plan.continue_burst_after_success;
    REQUIRE(engine.on_slot_burst_tx_result(alloc_feedback));

    in.sent_in_slot = 1u;
    in.slot_top_flag = false;
    npr::rf::MacSlotBurstPlanResult who_backup{};
    REQUIRE(engine.plan_slot_burst_tx(in, &who_backup));
    REQUIRE(who_backup.kind == npr::rf::SlotTxFrameKind::Who);

    npr::rf::MacSlotBurstTxFeedback who_feedback{};
    who_feedback.kind = who_backup.kind;
    who_feedback.tx_success = true;
    who_feedback.tx_done_us = 2'000'300u;
    who_feedback.continue_burst_after_success = who_backup.continue_burst_after_success;
    REQUIRE_FALSE(engine.on_slot_burst_tx_result(who_feedback));
}

TEST_CASE("master_mac_engine.allocates_all_slots_between_master_and_two_clients") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    constexpr uint8_t kPrefix0[2] = {0x33u, 0x44u};
    constexpr uint8_t kPrefix1[2] = {0x55u, 0x66u};
    REQUIRE(process_connect_and_who(engine, codec, 0x00u, kPrefix0, "OK5VAS-10", 0xC0A80040u, 2u, 80u, 100u, 70u));
    REQUIRE(process_connect_and_who(engine, codec, 0x01u, kPrefix1, "OK5VAS-20", 0xC0A80042u, 10u, 90u, 120u, 71u));

    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 1'000u;
    in.slot_budget = npr::rf::SlotTxTimeBudget{1'000u, 5'000u};

    npr::rf::MacSlotBurstPlanResult plan{};
    REQUIRE(engine.plan_slot_burst_tx(in, &plan));
    REQUIRE(plan.kind == npr::rf::SlotTxFrameKind::NullFrame);

    npr::rf::frames::DecodedFrame alloc_frame{};
    npr::rf::frames::TdmaAllocationFrame alloc{};
    REQUIRE(decode_allocation_frame(codec, plan.frame.data(), plan.frame_size, &alloc_frame, &alloc));
    REQUIRE(alloc.entry_count() == 3u);
    const auto* c0 = alloc.entry_at(0u);
    const auto* c1 = alloc.entry_at(1u);
    REQUIRE(c0 != nullptr);
    REQUIRE(c1 != nullptr);
    CHECK(c0->client_id == 0x00u);
    CHECK(c1->client_id == 0x01u);
    CHECK(c0->slot_count == 5u);
    CHECK(c1->slot_count == 5u);
}

TEST_CASE("master_mac_engine.schedules_host_ipv4_downlink_for_allocated_client") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    constexpr uint8_t kPrefix0[2] = {0x33u, 0x44u};
    REQUIRE(process_connect_and_who(engine, codec, 0x00u, kPrefix0, "OK5VAS-10", 0xC0A80040u, 2u, 80u, 100u, 70u));
    REQUIRE(flush_pending_connect_ack(engine, 900u, 900u, 5'000u));

    const auto ip_packet = make_ipv4_packet(0xC0A80040u, 120u);
    REQUIRE(engine.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));

    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 1'000u;
    in.slot_budget = npr::rf::SlotTxTimeBudget{1'000u, 5'000u};

    npr::rf::MacSlotBurstPlanResult alloc_plan{};
    REQUIRE(engine.plan_slot_burst_tx(in, &alloc_plan));
    REQUIRE(alloc_plan.kind == npr::rf::SlotTxFrameKind::NullFrame);

    npr::rf::MacSlotBurstTxFeedback alloc_feedback{};
    alloc_feedback.kind = alloc_plan.kind;
    alloc_feedback.tx_success = true;
    alloc_feedback.tx_done_us = 1'020u;
    alloc_feedback.continue_burst_after_success = alloc_plan.continue_burst_after_success;
    REQUIRE(engine.on_slot_burst_tx_result(alloc_feedback));

    in.sent_in_slot = 1u;
    in.slot_top_flag = false;
    npr::rf::MacSlotBurstPlanResult data_plan{};
    REQUIRE(engine.plan_slot_burst_tx(in, &data_plan));
    REQUIRE(data_plan.kind == npr::rf::SlotTxFrameKind::Ipv4);

    npr::rf::frames::FrameDecoder decoder{&codec};
    npr::rf::frames::DecodedFrame decoded{};
    REQUIRE(decoder.decode(data_plan.frame.data(), data_plan.frame_size, npr::protocol::kBroadcastClientId, true, &decoded));
    REQUIRE(decoded.kind == npr::rf::frames::FrameKind::Ipv4);
    CHECK(decoded.is_downlink);
    CHECK(decoded.source_client_id == 0x00u);
}

TEST_CASE("master_mac_engine.drops_unknown_uplink_destination_with_single_active_client") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    constexpr uint8_t kPrefix0[2] = {0x33u, 0x44u};
    REQUIRE(process_connect_and_who(engine, codec, 0x00u, kPrefix0, "OK5VAS-10", 0xC0A80040u, 2u, 80u, 100u, 70u));
    REQUIRE(flush_pending_connect_ack(engine, 900u, 900u, 5'000u));

    // 192.168.41.31 is outside assigned client NPR range (192.168.0.64/2).
    const auto ip_packet = make_ipv4_packet(0xC0A8291Fu, 120u);
    CHECK_FALSE(engine.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));
}

TEST_CASE("master_mac_engine.drops_unknown_uplink_destination_with_multiple_active_clients") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    constexpr uint8_t kPrefix0[2] = {0x33u, 0x44u};
    constexpr uint8_t kPrefix1[2] = {0x55u, 0x66u};
    REQUIRE(process_connect_and_who(engine, codec, 0x00u, kPrefix0, "OK5VAS-10", 0xC0A80040u, 2u, 80u, 100u, 70u));
    REQUIRE(process_connect_and_who(engine, codec, 0x01u, kPrefix1, "OK5VAS-20", 0xC0A80042u, 2u, 90u, 120u, 71u));
    REQUIRE(flush_pending_connect_acks(engine, 2u, 900u, 900u, 5'000u));

    const auto ip_packet = make_ipv4_packet(0xC0A8291Fu, 120u);
    CHECK_FALSE(engine.enqueue_ipv4_uplink_packet(ip_packet.data(), ip_packet.size()));
}

TEST_CASE("master_mac_engine.peek_then_consume_host_downlink_preserves_packet_until_commit") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    constexpr uint8_t kPrefix0[2] = {0x33u, 0x44u};
    REQUIRE(process_connect_and_who(engine, codec, 0x00u, kPrefix0, "OK5VAS-10", 0xC0A80040u, 2u, 80u, 100u, 70u));

    const std::vector<uint8_t> host_packet = make_ipv4_packet(0x0A0A0001u, 96u);
    std::array<uint8_t, 384u> packet{};
    size_t packet_size = 0u;
    REQUIRE(make_uplink_ipv4_segment_packet(
        codec,
        0x00u,
        0x05u,
        0u,
        true,
        host_packet,
        packet.data(),
        packet.size(),
        &packet_size
    ));

    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(packet.data(), packet_size, 1'000u, true, 65u, &rx));

    std::array<uint8_t, 256u> first{};
    std::array<uint8_t, 256u> second{};
    size_t first_size = 0u;
    size_t second_size = 0u;
    REQUIRE(engine.peek_ipv4_downlink_packet(first.data(), first.size(), &first_size));
    REQUIRE(engine.peek_ipv4_downlink_packet(second.data(), second.size(), &second_size));
    REQUIRE(first_size == host_packet.size());
    REQUIRE(second_size == host_packet.size());
    CHECK(std::memcmp(first.data(), host_packet.data(), host_packet.size()) == 0);
    CHECK(std::memcmp(second.data(), host_packet.data(), host_packet.size()) == 0);

    REQUIRE(engine.consume_ipv4_downlink_packet());
    CHECK_FALSE(engine.peek_ipv4_downlink_packet(first.data(), first.size(), &first_size));
}

TEST_CASE("master_mac_engine.moves_idle_clients_into_slow_multiframe_slots") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    constexpr uint8_t kPrefix0[2] = {0x33u, 0x44u};
    constexpr uint8_t kPrefix5[2] = {0x55u, 0x66u};
    REQUIRE(process_connect_and_who(engine, codec, 0x00u, kPrefix0, "OK5VAS-10", 0xC0A80040u, 2u, 80u, 100u, 70u));
    REQUIRE(process_connect_and_who(engine, codec, 0x01u, kPrefix5, "OK5VAS-20", 0xC0A80050u, 2u, 90u, 120u, 71u));
    REQUIRE(flush_pending_connect_ack(engine, 900u, 900u, 5'000u));

    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 1'000u;
    in.slot_budget = npr::rf::SlotTxTimeBudget{1'000u, 5'000u};

    for (uint32_t i = 0u; i < 32u; ++i) {
        npr::rf::MacSlotBurstPlanResult alloc_plan{};
        REQUIRE(engine.plan_slot_burst_tx(in, &alloc_plan));
        REQUIRE(alloc_plan.kind == npr::rf::SlotTxFrameKind::NullFrame);

        npr::rf::MacSlotBurstTxFeedback alloc_feedback{};
        alloc_feedback.kind = alloc_plan.kind;
        alloc_feedback.tx_success = true;
        alloc_feedback.tx_done_us = 1'020u + i;
        alloc_feedback.continue_burst_after_success = alloc_plan.continue_burst_after_success;
        REQUIRE(engine.on_slot_burst_tx_result(alloc_feedback) == alloc_plan.continue_burst_after_success);
    }

    npr::rf::MacSlotBurstPlanResult slow_alloc{};
    REQUIRE(engine.plan_slot_burst_tx(in, &slow_alloc));
    REQUIRE(slow_alloc.kind == npr::rf::SlotTxFrameKind::NullFrame);

    npr::rf::frames::DecodedFrame alloc_frame{};
    npr::rf::frames::TdmaAllocationFrame alloc{};
    REQUIRE(decode_allocation_frame(codec, slow_alloc.frame.data(), slow_alloc.frame_size, &alloc_frame, &alloc));
    REQUIRE(alloc.entry_count() == 3u);

    const auto* slow0 = alloc.entry_at(0u);
    const auto* slow5 = alloc.entry_at(1u);
    const auto* discovery = alloc.entry_at(2u);
    REQUIRE(slow0 != nullptr);
    REQUIRE(slow5 != nullptr);
    REQUIRE(discovery != nullptr);

    CHECK(slow0->client_id == 0x00u);
    CHECK(slow0->slot_count == 1u);
    CHECK(slow0->multiframe_period_code == 2u);
    CHECK(slow0->multiframe_period_id == 0u);

    CHECK(slow5->client_id == 0x01u);
    CHECK(slow5->slot_count == 1u);
    CHECK(slow5->multiframe_period_code == 2u);
    CHECK(slow5->multiframe_period_id == 1u);

    CHECK(slow0->offset_us == slow5->offset_us);
    CHECK(discovery->offset_us > slow5->offset_us);
    CHECK(discovery->client_id == npr::protocol::kDiscoveryClientId);
    CHECK(discovery->multiframe_period_code == 2u);
    CHECK(discovery->multiframe_period_id == 3u);
}

TEST_CASE("master_mac_engine.expires_stale_clients_from_allocation_and_who_cache") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    constexpr uint8_t kPrefix0[2] = {0x33u, 0x44u};
    REQUIRE(process_connect_and_who(engine, codec, 0x00u, kPrefix0, "OK5VAS-10", 0xC0A80040u, 2u, 80u, 100u, 70u));

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> snapshot{};
    size_t count = engine.who_cache_snapshot(snapshot.data(), snapshot.size());
    REQUIRE(find_who_entry(snapshot, count, 0x00u, 0x00u) != nullptr);

    npr::rf::MacTickPlan tick{};
    npr::rf::MacTickInput tick_in{};
    tick_in.now_us = 300'000'200u;
    tick_in.radio_rx_only = false;
    tick_in.slot_alarm_armed = false;
    tick_in.tx_prep_advance_us = 0u;
    engine.tick(tick_in, &tick);

    snapshot = {};
    count = engine.who_cache_snapshot(snapshot.data(), snapshot.size());
    CHECK(find_who_entry(snapshot, count, 0x00u, 0x00u) == nullptr);

    npr::rf::MacSlotBurstPlanInput in{};
    in.slot_top_flag = true;
    in.sent_in_slot = 0u;
    in.now_us = 20'000'300u;
    in.slot_budget = npr::rf::SlotTxTimeBudget{20'000'300u, 5'000u};

    npr::rf::MacSlotBurstPlanResult plan{};
    REQUIRE(engine.plan_slot_burst_tx(in, &plan));
    REQUIRE(plan.kind == npr::rf::SlotTxFrameKind::NullFrame);

    npr::rf::frames::DecodedFrame alloc_frame{};
    npr::rf::frames::TdmaAllocationFrame alloc{};
    REQUIRE(decode_allocation_frame(codec, plan.frame.data(), plan.frame_size, &alloc_frame, &alloc));
    REQUIRE(alloc.entry_count() == 1u);
    const auto* discovery = alloc.entry_at(0u);
    REQUIRE(discovery != nullptr);
    CHECK(discovery->client_id == npr::protocol::kDiscoveryClientId);
}

TEST_CASE("master_mac_engine.enters_idle_rx_only_after_timeout_without_clients") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);
    CHECK(engine.connected());

    npr::rf::MacTickPlan tick{};
    npr::rf::MacTickInput in{};
    in.now_us = 31'000'000u;
    in.radio_rx_only = false;
    in.slot_alarm_armed = false;
    in.tx_prep_advance_us = 0u;
    engine.tick(in, &tick);
    CHECK_FALSE(engine.connected());

    CHECK(tick.unslotted_action == npr::rf::MacUnslottedAction::None);
    CHECK(tick.slot_alarm_action == npr::rf::MacSlotAlarmAction::None);

    npr::rf::MacSlotBurstPlanInput slot_in{};
    slot_in.slot_top_flag = true;
    slot_in.sent_in_slot = 0u;
    slot_in.now_us = in.now_us;
    slot_in.slot_budget = npr::rf::SlotTxTimeBudget{in.now_us, 5'000u};
    npr::rf::MacSlotBurstPlanResult plan{};
    REQUIRE(engine.plan_slot_burst_tx(slot_in, &plan));
    CHECK(plan.kind == npr::rf::SlotTxFrameKind::None);
    CHECK(plan.status == npr::rf::MacSlotBurstPlanStatus::NoFrame);
}

TEST_CASE("master_mac_engine.wakes_from_idle_rx_only_on_connect_request") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);
    CHECK(engine.connected());

    npr::rf::MacTickPlan tick{};
    npr::rf::MacTickInput sleep_in{};
    sleep_in.now_us = 31'000'000u;
    sleep_in.radio_rx_only = false;
    sleep_in.slot_alarm_armed = false;
    sleep_in.tx_prep_advance_us = 0u;
    engine.tick(sleep_in, &tick);
    CHECK_FALSE(engine.connected());

    constexpr uint8_t kPrefix0[2] = {0x33u, 0x44u};
    std::array<uint8_t, 384u> req_packet{};
    size_t req_packet_size = 0u;
    REQUIRE(make_connect_req_packet(codec, kPrefix0, "OK5VAS-10", 2u, req_packet.data(), req_packet.size(), &req_packet_size));
    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(req_packet.data(), req_packet_size, 31'000'100u, false, 0u, &rx));

    npr::rf::MacTickInput wake_in{};
    wake_in.now_us = 31'000'110u;
    wake_in.radio_rx_only = false;
    wake_in.slot_alarm_armed = false;
    wake_in.tx_prep_advance_us = 0u;
    engine.tick(wake_in, &tick);
    CHECK(engine.connected());

    CHECK(tick.unslotted_action == npr::rf::MacUnslottedAction::SignalingReply);
    CHECK(tick.slot_alarm_action == npr::rf::MacSlotAlarmAction::Arm);
}

TEST_CASE("master_mac_engine.does_not_enter_idle_rx_only_with_active_client") {
    const auto profile = test_profile();
    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec{};
    npr::rf::MasterMacEngine engine{};
    REQUIRE(engine.init(make_master_init(profile, diagnostics, codec)));
    engine.reset(0u);

    constexpr uint8_t kPrefix0[2] = {0x33u, 0x44u};
    REQUIRE(process_connect_and_who(engine, codec, 0x00u, kPrefix0, "OK5VAS-10", 0xC0A80040u, 2u, 80u, 100u, 70u));
    REQUIRE(flush_pending_connect_ack(engine, 900u, 900u, 5'000u));

    std::array<uint8_t, 384u> who_packet{};
    size_t who_packet_size = 0u;
    REQUIRE(make_who_packet(codec, 0x00u, kPrefix0, "OK5VAS-10", 0xC0A80040u, 2u, who_packet.data(), who_packet.size(), &who_packet_size));
    npr::rf::MacRxProcessResult rx{};
    REQUIRE(engine.process_received_packet(who_packet.data(), who_packet_size, 29'500'000u, true, 70u, &rx));

    npr::rf::MacTickPlan tick{};
    npr::rf::MacTickInput in{};
    in.now_us = 31'000'000u;
    in.radio_rx_only = false;
    in.slot_alarm_armed = false;
    in.tx_prep_advance_us = 0u;
    engine.tick(in, &tick);

    CHECK(tick.slot_alarm_action == npr::rf::MacSlotAlarmAction::Arm);
}
