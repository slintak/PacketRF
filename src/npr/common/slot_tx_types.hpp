#pragma once

#include <cstdint>

namespace npr::rf {

/**
 * Frame class selected for one uplink TX opportunity.
 */
enum class SlotTxFrameKind : uint8_t {
    None = 0,
    Ipv4 = 1,
    ConnectReq = 2,
    Who = 3,
    NullFrame = 4,
    Disconnect = 5,
};

/**
 * Time window available for one TDMA uplink transmission burst.
 */
struct SlotTxTimeBudget final {
    /// Slot start timestamp on local monotonic timeline.
    uint64_t slot_start_us = 0;
    /// Usable transmit window length inside the slot.
    uint32_t slot_budget_us = 0;

    /// Returns `true` when budget contains positive transmit time.
    [[nodiscard]] bool valid() const {
        return slot_budget_us > 0u;
    }

    /// Returns absolute end timestamp of the transmit window.
    [[nodiscard]] uint64_t slot_end_us() const {
        return slot_start_us + static_cast<uint64_t>(slot_budget_us);
    }
};

}  // namespace npr::rf
