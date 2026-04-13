#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "npr/mac/tdma_sync_state.hpp"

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
        .approx_byte_duration_us = 0u,
        .tx_decide_preamble_us = 0u,
        .tx_first_frame_extra_us = 0u,
        .rx_sync_to_top_us = 0u,
        .si4463_config = nullptr,
        .si4463_config_size = 0u,
    };
}

}  // namespace

// Verifies sync/allocation age windows from one valid TOP+allocation update.
// Expected: validity flips to false exactly after configured age limits.
TEST_CASE("tdma_sync_state.sync_and_allocation_validity_window") {
    npr::rf::TdmaSyncState sched{};
    const auto profile = test_profile();
    sched.init(profile);

    const uint8_t tdma_top = static_cast<uint8_t>(0x40u | 0x20u | 0x05u);
    sched.on_downlink_tdma_byte(tdma_top, 10'000u);
    sched.update_allocation(200u, 2u, 0u, 0u, 10'000u);

    REQUIRE(sched.sync_valid(14'000u));
    REQUIRE_FALSE(sched.sync_valid(14'001u));
    REQUIRE(sched.allocation_valid(12'000u));
    REQUIRE_FALSE(sched.allocation_valid(12'001u));
}

// Verifies explicit allocation invalidation path used when fresh alloc omits local client.
// Expected: allocation becomes invalid immediately and no next slot can be scheduled.
TEST_CASE("tdma_sync_state.clear_allocation_invalidates_slot_schedule_immediately") {
    npr::rf::TdmaSyncState sched{};
    const auto profile = test_profile();
    sched.init(profile);

    const uint8_t tdma_top = static_cast<uint8_t>(0x40u | 0x20u | 0x05u);
    sched.on_downlink_tdma_byte(tdma_top, 10'000u);
    sched.update_allocation(200u, 2u, 0u, 0u, 10'000u);

    REQUIRE(sched.allocation_valid(10'100u));
    uint64_t next = 0u;
    REQUIRE(sched.next_slot_start_us(10'001u, &next));

    sched.clear_allocation();
    REQUIRE_FALSE(sched.allocation_valid(10'100u));
    REQUIRE(sched.slot_budget_us() == 0u);
    REQUIRE_FALSE(sched.next_slot_start_us(10'001u, &next));
}

// Verifies basic slot computation and derived slot budget formula.
// Expected: next slot aligns to offset and budget matches slot+margin expression.
TEST_CASE("tdma_sync_state.next_slot_basic_and_budget") {
    npr::rf::TdmaSyncState sched{};
    const auto profile = test_profile();
    sched.init(profile);

    const uint8_t tdma_top = static_cast<uint8_t>(0x40u | 0x20u | 0x05u);
    sched.on_downlink_tdma_byte(tdma_top, 10'000u);
    sched.update_allocation(200u, 2u, 0u, 0u, 10'000u);

    REQUIRE(sched.slot_budget_us() == 210u);

    uint64_t next = 0u;
    REQUIRE(sched.next_slot_start_us(10'001u, &next));
    REQUIRE(next == 10'200u);
}

// Verifies multiframe filtering logic for non-zero period code/id.
// Expected: scheduler skips non-matching frame IDs and returns first matching frame slot.
TEST_CASE("tdma_sync_state.multiframe_filtering") {
    npr::rf::TdmaSyncState sched{};
    const auto profile = test_profile();
    sched.init(profile);

    // Last observed frame counter = 5 (odd). With mask=1 and id=0, next usable frame is 6.
    const uint8_t tdma_top = static_cast<uint8_t>(0x40u | 0x20u | 0x05u);
    sched.on_downlink_tdma_byte(tdma_top, 10'000u);
    sched.update_allocation(200u, 1u, 1u, 0u, 10'000u);

    uint64_t next = 0u;
    REQUIRE(sched.next_slot_start_us(10'001u, &next));
    REQUIRE(next == 11'200u);
}

// Verifies that only downlink TOP bytes can establish sync reference.
// Expected: uplink or non-TOP bytes never mark sync as valid.
TEST_CASE("tdma_sync_state.ignores_non_downlink_or_non_top") {
    npr::rf::TdmaSyncState sched{};
    const auto profile = test_profile();
    sched.init(profile);

    // Uplink byte (direction bit clear) must not create sync.
    sched.on_downlink_tdma_byte(0x20u | 0x07u, 1'000u);
    REQUIRE_FALSE(sched.sync_valid(1'000u));

    // Downlink without TOP marker also must not create sync.
    sched.on_downlink_tdma_byte(0x40u | 0x07u, 2'000u);
    REQUIRE_FALSE(sched.sync_valid(2'000u));
}

// Verifies slot budget math on long allocations and guard against slot_count=0 overwrite.
// Expected: initial budget is kept when zero-length allocation update arrives.
TEST_CASE("tdma_sync_state.slot_budget_formula_and_zero_length_update") {
    npr::rf::TdmaSyncState sched{};
    const auto profile = test_profile();
    sched.init(profile);

    const uint8_t tdma_top = static_cast<uint8_t>(0x40u | 0x20u | 0x05u);
    sched.on_downlink_tdma_byte(tdma_top, 10'000u);

    // 15 microslots => 15*100 + 14*10 = 1640 us
    sched.update_allocation(200u, 15u, 0u, 0u, 10'000u);
    REQUIRE(sched.slot_budget_us() == 1'640u);

    // slot_count=0 must not override previously valid allocation.
    sched.update_allocation(250u, 0u, 0u, 0u, 10'100u);
    REQUIRE(sched.slot_budget_us() == 1'640u);
}

// Verifies maximum multiframe mask path (`period_code=7`).
// Expected: next slot is returned only on frame IDs matching mask/id constraint.
TEST_CASE("tdma_sync_state.multiframe_mask_period_code_7") {
    npr::rf::TdmaSyncState sched{};
    const auto profile = test_profile();
    sched.init(profile);

    // Frame counter starts at 5. With mask=31 and id=7, first matching frame is 7.
    const uint8_t tdma_top = static_cast<uint8_t>(0x40u | 0x20u | 0x05u);
    sched.on_downlink_tdma_byte(tdma_top, 10'000u);
    sched.update_allocation(200u, 1u, 7u, 7u, 10'000u);

    uint64_t next = 0u;
    REQUIRE(sched.next_slot_start_us(10'001u, &next));
    REQUIRE(next == 12'200u);
}

// Verifies scheduler guard that avoids too-near slot starts.
// Expected: candidate slot <= now+50us is skipped and next frame slot is selected.
TEST_CASE("tdma_sync_state.next_slot_has_50us_guard") {
    npr::rf::TdmaSyncState sched{};
    const auto profile = test_profile();
    sched.init(profile);

    const uint8_t tdma_top = static_cast<uint8_t>(0x40u | 0x20u | 0x05u);
    sched.on_downlink_tdma_byte(tdma_top, 10'000u);
    sched.update_allocation(200u, 1u, 0u, 0u, 10'000u);

    uint64_t next = 0u;
    // Candidate 10'200 is not accepted because scheduler requires slot_start > now+50.
    REQUIRE(sched.next_slot_start_us(10'150u, &next));
    REQUIRE(next == 11'200u);
}
