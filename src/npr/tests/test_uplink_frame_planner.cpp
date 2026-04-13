#include <array>
#include <cstddef>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "npr/common/frame_codec.hpp"
#include "npr/frames/ipv4_frame.hpp"
#include "npr/frames/null_frame.hpp"
#include "npr/frames/signaling_frame.hpp"
#include "npr/protocol.hpp"
#include "npr/mac/uplink_frame_planner.hpp"

namespace {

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

npr::rf::NprNetworkConfig make_valid_config() {
    npr::rf::NprNetworkConfig cfg{};
    cfg.valid = true;
    cfg.ip_start = 0xC0A80041u;
    cfg.ip_size = 3u;
    cfg.modem_ip = 0xC0A80001u;
    cfg.master_callsign_field[0] = 0x33u;
    cfg.master_callsign_field[1] = 0x44u;
    cfg.master_callsign_field[2] = 'M';
    cfg.master_callsign_field[3] = 'S';
    return cfg;
}

npr::rf::SlotPlanInput make_base_slot_input() {
    npr::rf::SlotPlanInput in{};
    static constexpr uint8_t kPrefix[2] = {0x12u, 0x34u};
    in.client_id = 0x01u;
    in.callsign_prefix = kPrefix;
    in.callsign_suffix = "OK5VAS-RP";
    in.requested_ip_size = 2u;
    in.min_requested_ip_size = 2u;
    in.top_flag = true;
    in.uplink_buffer_state = 4u;
    in.network_config = nullptr;
    in.slot_budget.slot_start_us = 10'000u;
    in.slot_budget.slot_budget_us = 1'000u;
    in.now_us = 10'100u;
    in.slot_tx_safety_us = 50u;
    in.estimated_ipv4_tx_us = 500u;
    in.estimated_signaling_tx_us = 220u;
    in.estimated_null_tx_us = 180u;
    return in;
}

}  // namespace

TEST_CASE("uplink_frame_planner.build_connect_request") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::UplinkFramePlanner scheduler{};

    static constexpr uint8_t kPrefix[2] = {0x12u, 0x34u};
    npr::rf::ConnectRequestBuildInput in{};
    in.client_id = npr::protocol::kDiscoveryClientId;
    in.callsign_prefix = kPrefix;
    in.callsign_suffix = "OK5VAS-RP";
    in.requested_ip_size = 1u;
    in.min_requested_ip_size = 2u;
    in.top_flag = true;
    in.uplink_buffer_state = 7u;

    std::array<uint8_t, 384u> frame{};
    size_t frame_size = 0u;
    REQUIRE(scheduler.build_connect_request(codec, in, frame.data(), frame.size(), &frame_size));
    REQUIRE(frame_size > 1u);

    std::array<uint8_t, 384u> decoded{};
    size_t decoded_size = 0u;
    REQUIRE(decode_frame(codec, frame.data(), frame_size, decoded.data(), decoded.size(), &decoded_size));
    REQUIRE(decoded[1u] == npr::protocol::proto_id::kSignaling);
    REQUIRE(decoded[2u] == npr::protocol::signaling_type::kConnectReq);
}

TEST_CASE("uplink_frame_planner.plan_slot_frame_selects_connect_for_unconnected") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::UplinkFramePlanner scheduler{};
    npr::rf::SlotPlanInput in = make_base_slot_input();
    in.connected = false;
    in.connect_req_pending = true;
    in.who_pending = false;
    in.ipv4_available = false;

    npr::rf::SlotPlanResult out{};
    REQUIRE(scheduler.plan_slot_frame(codec, in, &out));
    REQUIRE(out.status == npr::rf::SlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::ConnectReq);
    REQUIRE(out.frame_size > 0u);
}

TEST_CASE("uplink_frame_planner.plan_slot_frame_prefers_ipv4_for_connected") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::UplinkFramePlanner scheduler{};
    npr::rf::SlotPlanInput in = make_base_slot_input();
    const std::array<uint8_t, 6u> payload{0x45u, 0x00u, 0x00u, 0x54u, 0x12u, 0x34u};
    in.connected = true;
    in.connect_req_pending = false;
    in.who_pending = true;
    in.ipv4_available = true;
    in.ipv4_segment_ready = true;
    in.ipv4_segment.payload = payload.data();
    in.ipv4_segment.payload_size = payload.size();
    in.ipv4_segment.segmenter = npr::protocol::segmenter::make(1u, true, 0u);
    auto netcfg = make_valid_config();
    in.network_config = &netcfg;

    npr::rf::SlotPlanResult out{};
    REQUIRE(scheduler.plan_slot_frame(codec, in, &out));
    REQUIRE(out.status == npr::rf::SlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Ipv4);
    REQUIRE(out.frame_size > 0u);
}

TEST_CASE("uplink_frame_planner.plan_slot_frame_falls_back_from_ipv4_to_who") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::UplinkFramePlanner scheduler{};
    npr::rf::SlotPlanInput in = make_base_slot_input();
    auto netcfg = make_valid_config();
    in.connected = true;
    in.connect_req_pending = false;
    in.who_pending = true;
    in.ipv4_available = true;
    in.ipv4_segment_ready = false;
    in.network_config = &netcfg;
    in.downlink_rssi_valid = true;
    in.downlink_rssi = 111u;

    npr::rf::SlotPlanResult out{};
    REQUIRE(scheduler.plan_slot_frame(codec, in, &out));
    REQUIRE(out.status == npr::rf::SlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::Who);
}

TEST_CASE("uplink_frame_planner.plan_slot_frame_budget_fallback_to_null") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::UplinkFramePlanner scheduler{};
    npr::rf::SlotPlanInput in = make_base_slot_input();
    in.connected = true;
    in.connect_req_pending = false;
    in.who_pending = false;
    in.ipv4_available = true;
    in.ipv4_segment_ready = true;
    in.slot_budget.slot_start_us = 10'000u;
    in.slot_budget.slot_budget_us = 600u;
    in.now_us = 10'450u;
    in.slot_tx_safety_us = 20u;
    in.estimated_ipv4_tx_us = 300u;
    in.estimated_null_tx_us = 100u;

    const std::array<uint8_t, 8u> payload{0x45u, 0x00u, 0x00u, 0x58u, 0xAAu, 0xBBu, 0xCCu, 0xDDu};
    in.ipv4_segment.payload = payload.data();
    in.ipv4_segment.payload_size = payload.size();
    in.ipv4_segment.segmenter = npr::protocol::segmenter::make(2u, true, 0u);

    npr::rf::SlotPlanResult out{};
    REQUIRE(scheduler.plan_slot_frame(codec, in, &out));
    REQUIRE(out.status == npr::rf::SlotPlanStatus::FrameReady);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::NullFrame);
    REQUIRE(out.frame_size > 0u);

    std::array<uint8_t, 384u> decoded{};
    size_t decoded_size = 0u;
    REQUIRE(decode_frame(codec, out.frame.data(), out.frame_size, decoded.data(), decoded.size(), &decoded_size));
    REQUIRE(npr::rf::frames::NullFrame::decode(decoded.data(), decoded_size));
}

TEST_CASE("uplink_frame_planner.plan_slot_frame_no_frame_when_idle_unconnected") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::UplinkFramePlanner scheduler{};
    npr::rf::SlotPlanInput in = make_base_slot_input();
    in.connected = false;
    in.connect_req_pending = false;
    in.who_pending = false;
    in.ipv4_available = false;

    npr::rf::SlotPlanResult out{};
    REQUIRE(scheduler.plan_slot_frame(codec, in, &out));
    REQUIRE(out.status == npr::rf::SlotPlanStatus::NoFrame);
    REQUIRE(out.kind == npr::rf::SlotTxFrameKind::None);
}
