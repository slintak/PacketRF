#include "npr/phy/tdm_slot_timing_controller.hpp"

#include <algorithm>

namespace {

constexpr uint32_t kTxPrepExtraMinUs = 0u;
constexpr uint32_t kTxPrepExtraMaxUs = 3'000u;
constexpr uint32_t kWakeLateGuardUs = 100u;
constexpr int32_t kDesiredStartCmdLeadDefaultUs = 1600;
constexpr int32_t kDesiredStartCmdLeadMinUs = 1000;
constexpr int32_t kDesiredStartCmdLeadMaxUs = 2600;

}  // namespace

namespace npr::rf {

void TdmSlotTimingController::reset() {
    prep_extra_us_ = kTxPrepExtraMinUs;
    desired_start_cmd_lead_us_ = kDesiredStartCmdLeadDefaultUs;
}

void TdmSlotTimingController::on_tx_timing(
    const uint64_t tx_call_us,
    const uint64_t slot_alarm_us,
    const uint64_t slot_target_us,
    const uint64_t start_tx_cmd_us
) {
    if (slot_target_us == 0u || slot_alarm_us == 0u || start_tx_cmd_us == 0u) {
        return;
    }

    // Minimal prep adaptation: keep enough margin for observed wake lateness.
    if (tx_call_us > slot_alarm_us) {
        const uint32_t wake_late_us = static_cast<uint32_t>(tx_call_us - slot_alarm_us);
        const uint32_t target_extra =
            std::min<uint32_t>(kTxPrepExtraMaxUs, wake_late_us + kWakeLateGuardUs);
        prep_extra_us_ = std::max(prep_extra_us_, target_extra);
    } else if (prep_extra_us_ > kTxPrepExtraMinUs) {
        // Slow decay keeps state simple while avoiding permanent overshoot.
        --prep_extra_us_;
    }
}

void TdmSlotTimingController::on_master_ta_feedback(const int16_t timing_advance_us, const uint64_t /*now_us*/) {
    const int32_t mapped_lead =
        kDesiredStartCmdLeadDefaultUs + static_cast<int32_t>(timing_advance_us);
    desired_start_cmd_lead_us_ = std::clamp(
        mapped_lead,
        kDesiredStartCmdLeadMinUs,
        kDesiredStartCmdLeadMaxUs
    );
}

}  // namespace npr::rf
