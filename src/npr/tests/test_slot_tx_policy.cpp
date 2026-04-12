#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "npr/mac/uplink_frame_planner.hpp"

TEST_CASE("slot_tx_policy.select_connected_priority") {
    using npr::rf::SlotTxDecisionInput;
    using npr::rf::SlotTxFrameKind;
    using npr::rf::UplinkFramePlanner;

    SlotTxDecisionInput in{};
    in.connected = true;
    in.connect_req_pending = true;
    in.who_pending = true;
    in.ipv4_available = true;
    REQUIRE(UplinkFramePlanner::select_next_frame_kind(in) == SlotTxFrameKind::Ipv4);

    in.ipv4_available = false;
    REQUIRE(UplinkFramePlanner::select_next_frame_kind(in) == SlotTxFrameKind::ConnectReq);

    in.connect_req_pending = false;
    REQUIRE(UplinkFramePlanner::select_next_frame_kind(in) == SlotTxFrameKind::Who);

    in.who_pending = false;
    REQUIRE(UplinkFramePlanner::select_next_frame_kind(in) == SlotTxFrameKind::NullFrame);

    in.maintenance_sent_in_slot = true;
    REQUIRE(UplinkFramePlanner::select_next_frame_kind(in) == SlotTxFrameKind::None);
}

TEST_CASE("slot_tx_policy.select_unconnected_behavior") {
    using npr::rf::SlotTxDecisionInput;
    using npr::rf::SlotTxFrameKind;
    using npr::rf::UplinkFramePlanner;

    SlotTxDecisionInput in{};
    in.connected = false;
    in.connect_req_pending = true;
    REQUIRE(UplinkFramePlanner::select_next_frame_kind(in) == SlotTxFrameKind::ConnectReq);

    in.connect_req_pending = false;
    REQUIRE(UplinkFramePlanner::select_next_frame_kind(in) == SlotTxFrameKind::None);

    in.connect_req_pending = true;
    in.maintenance_sent_in_slot = true;
    REQUIRE(UplinkFramePlanner::select_next_frame_kind(in) == SlotTxFrameKind::None);
}

TEST_CASE("slot_tx_policy.time_budget_guard") {
    using npr::rf::UplinkFramePlanner;
    using npr::rf::SlotTxTimeBudget;

    SlotTxTimeBudget budget{};
    budget.slot_start_us = 10'000u;
    budget.slot_budget_us = 20'000u;  // slot ends at 30'000

    REQUIRE(UplinkFramePlanner::has_time_for_frame(budget, 10'100u, 8'000u, 500u));
    REQUIRE(UplinkFramePlanner::has_time_for_frame(budget, 20'000u, 9'000u, 1'000u));
    REQUIRE_FALSE(UplinkFramePlanner::has_time_for_frame(budget, 21'000u, 9'000u, 1'000u));
    REQUIRE_FALSE(UplinkFramePlanner::has_time_for_frame(budget, 30'000u, 1'000u, 0u));

    SlotTxTimeBudget no_budget{};
    REQUIRE(UplinkFramePlanner::has_time_for_frame(no_budget, 99'000u, 50'000u, 0u));
}
