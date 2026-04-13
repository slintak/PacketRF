#pragma once

#include <cstdint>

#include "npr/common/radio_profile.hpp"

namespace npr::rf {

/**
 * Tracks NPR TDMA sync/allocation state from received downlink frames and predicts next local uplink slot start.
 */
class TdmaSyncState final {
public:
    /**
     * Resets scheduler state and binds radio timing profile used by all slot computations.
     */
    void init(const RadioProfile& profile);

    /**
     * Updates TDMA sync epoch from received downlink TDMA header byte sampled at `rx_time_us`.
     */
    void on_downlink_tdma_byte(uint8_t tdma_byte, uint64_t rx_time_us);

    /**
     * Applies latest allocation tuple (offset, slot count, multiframe filter) observed at `rx_time_us`.
     */
    void update_allocation(uint32_t offset_us, uint8_t slot_count, uint8_t multiframe_period_code, uint8_t multiframe_id, uint64_t rx_time_us);

    /**
     * Returns true while sync age stays inside protocol validity window.
     */
    bool sync_valid(uint64_t now_us) const;

    /**
     * Returns true while allocation age stays inside protocol validity window.
     */
    bool allocation_valid(uint64_t now_us) const;

    /**
     * Invalidates current allocation immediately (used when fresh alloc frame no longer contains local client).
     */
    void clear_allocation();

    /**
     * Returns age of last sync marker in microseconds, or UINT64_MAX when no sync exists.
     */
    uint64_t sync_age_us(uint64_t now_us) const;

    /**
     * Returns age of last allocation frame in microseconds, or UINT64_MAX when no allocation exists.
     */
    uint64_t allocation_age_us(uint64_t now_us) const;

    /**
     * Computes first future slot start that matches current multiframe filter and stores it into `tx_start_us`.
     */
    bool next_slot_start_us(uint64_t now_us, uint64_t* tx_start_us) const;

    /**
     * Returns aggregated TX time budget of currently allocated contiguous microslots.
     */
    uint32_t slot_budget_us() const;

private:
    const RadioProfile* profile_ = nullptr;
    bool sync_valid_ = false;
    bool alloc_valid_ = false;
    uint8_t last_frame_counter_ = 0;
    uint64_t last_sync_us_ = 0;
    uint64_t last_alloc_us_ = 0;
    uint32_t alloc_offset_us_ = 0;
    uint32_t slot_budget_us_ = 0;
    uint8_t multiframe_mask_ = 0;
    uint8_t multiframe_id_ = 0;
};

}  // namespace npr::rf
