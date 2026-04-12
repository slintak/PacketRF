#pragma once

#include <cstdint>

namespace npr::rf {

/**
 * Minimal placeholder for TX timing preparation and TA lead mapping.
 *
 * This intentionally avoids multi-loop control behavior. It only:
 * - tracks basic timing diagnostics from observed TX events,
 * - maps latest master TA sample to desired start-command lead.
 *
 * The goal is a predictable baseline implementation while deeper TA control
 * is redesigned.
 */
class TdmSlotTimingController final {
public:
    /**
     * Resets controller state, adaptation gains, and accumulated diagnostics counters.
     */
    void reset();

    /**
     * Returns additive preparation margin applied before slot alarm scheduling.
     */
    uint32_t tx_prep_extra_us() const { return prep_extra_us_; }

    /**
     * Returns desired negative offset between START_TX command issue time and slot target.
     */
    int32_t desired_start_cmd_lead_us() const { return desired_start_cmd_lead_us_; }

    /**
     * Updates controller with measured TX timing points from one slotted transmission.
     */
    void on_tx_timing(
        uint64_t tx_call_us,
        uint64_t slot_alarm_us,
        uint64_t slot_target_us,
        uint64_t start_tx_cmd_us
    );

    /**
     * Applies master TA feedback sample to slowly correct desired start-command lead.
     */
    void on_master_ta_feedback(int16_t timing_advance_us, uint64_t now_us);

private:
    uint32_t prep_extra_us_ = 0u;
    int32_t desired_start_cmd_lead_us_ = 0;
};

}  // namespace npr::rf
