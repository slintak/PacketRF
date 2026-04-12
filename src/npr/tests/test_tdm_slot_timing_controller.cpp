#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "npr/phy/tdm_slot_timing_controller.hpp"

// Baseline after reset: controller starts from deterministic defaults.
TEST_CASE("tdm_slot_timing_controller.reset_defaults") {
    npr::rf::TdmSlotTimingController ctrl{};
    ctrl.reset();
    REQUIRE(ctrl.tx_prep_extra_us() == 0u);
    REQUIRE(ctrl.desired_start_cmd_lead_us() == 1600);
}

// Placeholder timing path: records slot metrics and raises prep margin from wake lateness.
TEST_CASE("tdm_slot_timing_controller.on_tx_timing_records_metrics_and_updates_prep") {
    npr::rf::TdmSlotTimingController ctrl{};
    ctrl.reset();

    ctrl.on_tx_timing(
        10'100u,   // tx_call_us (100us after alarm)
        10'000u,   // slot_alarm_us
        12'000u,   // slot_target_us
        12'300u    // start_tx_cmd_us (late by +300us)
    );

    REQUIRE(ctrl.tx_prep_extra_us() >= 200u);  // wake_late + guard
}

// Placeholder TA mapping: latest TA sample directly maps to desired lead with clamping.
TEST_CASE("tdm_slot_timing_controller.master_ta_feedback_maps_to_lead") {
    npr::rf::TdmSlotTimingController ctrl{};
    ctrl.reset();

    ctrl.on_master_ta_feedback(250, 1'000u);
    REQUIRE(ctrl.desired_start_cmd_lead_us() == 1850);

    ctrl.on_master_ta_feedback(2'000, 2'000u);  // clamp high
    REQUIRE(ctrl.desired_start_cmd_lead_us() == 2600);

    ctrl.on_master_ta_feedback(-2'000, 3'000u);  // clamp low
    REQUIRE(ctrl.desired_start_cmd_lead_us() == 1000);
}
