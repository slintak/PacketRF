#include "npr/mac/tdma_sync_state.hpp"

#include <array>

namespace {

constexpr std::array<uint8_t, 8> kMultiframeMaskLut = {0u, 1u, 3u, 7u, 15u, 31u, 31u, 31u};

}  // namespace

namespace npr::rf {

void TdmaSyncState::init(const RadioProfile& profile) {
    profile_ = &profile;
    sync_valid_ = false;
    alloc_valid_ = false;
    last_frame_counter_ = 0;
    last_sync_us_ = 0;
    last_alloc_us_ = 0;
    alloc_offset_us_ = 0;
    slot_budget_us_ = 0;
    multiframe_mask_ = 0;
    multiframe_id_ = 0;
}

void TdmaSyncState::on_downlink_tdma_byte(const uint8_t tdma_byte, const uint64_t rx_time_us) {
    if ((tdma_byte & 0x40u) == 0u) {
        return;
    }
    if ((tdma_byte & 0x20u) != 0u) {
        last_sync_us_ = rx_time_us;
        last_frame_counter_ = tdma_byte & 0x1Fu;
        sync_valid_ = true;
    }
}

void TdmaSyncState::update_allocation(
    const uint32_t offset_us,
    const uint8_t slot_count,
    const uint8_t multiframe_period_code,
    const uint8_t multiframe_id,
    const uint64_t rx_time_us
) {
    if (profile_ == nullptr || slot_count == 0u) {
        return;
    }
    alloc_offset_us_ = offset_us;
    slot_budget_us_ =
        (static_cast<uint32_t>(slot_count) * profile_->microslot_duration_us) +
        ((slot_count > 0u) ? (static_cast<uint32_t>(slot_count - 1u) * profile_->interslot_margin_us) : 0u);
    multiframe_mask_ = kMultiframeMaskLut[multiframe_period_code & 0x07u];
    multiframe_id_ = multiframe_id & 0x0Fu;
    last_alloc_us_ = rx_time_us;
    alloc_valid_ = true;
}

bool TdmaSyncState::sync_valid(const uint64_t now_us) const {
    if (!sync_valid_ || profile_ == nullptr) {
        return false;
    }
    const uint64_t max_age = static_cast<uint64_t>(profile_->tdma_frame_duration_us) * 4ull;
    return (now_us - last_sync_us_) <= max_age;
}

bool TdmaSyncState::allocation_valid(const uint64_t now_us) const {
    if (!alloc_valid_ || profile_ == nullptr) {
        return false;
    }
    // Legacy-equivalent safety: never keep transmitting for long on stale allocation.
    // Allocation is expected frequently enough that 2 frame periods is a safe upper bound.
    const uint64_t max_age = static_cast<uint64_t>(profile_->tdma_frame_duration_us) * 2ull;
    return (now_us - last_alloc_us_) <= max_age;
}

void TdmaSyncState::clear_allocation() {
    alloc_valid_ = false;
    last_alloc_us_ = 0u;
    alloc_offset_us_ = 0u;
    slot_budget_us_ = 0u;
    multiframe_mask_ = 0u;
    multiframe_id_ = 0u;
}

uint64_t TdmaSyncState::sync_age_us(const uint64_t now_us) const {
    return sync_valid_ ? (now_us - last_sync_us_) : UINT64_MAX;
}

uint64_t TdmaSyncState::allocation_age_us(const uint64_t now_us) const {
    return alloc_valid_ ? (now_us - last_alloc_us_) : UINT64_MAX;
}

bool TdmaSyncState::next_slot_start_us(const uint64_t now_us, uint64_t* tx_start_us) const {
    if (tx_start_us == nullptr || profile_ == nullptr || !sync_valid(now_us) || !allocation_valid(now_us)) {
        return false;
    }

    uint64_t top_us = last_sync_us_;
    uint8_t frame_counter = last_frame_counter_ & 0x1Fu;
    for (size_t i = 0; i < 96; ++i) {
        const uint64_t slot_start = top_us + alloc_offset_us_;
        if (slot_start > now_us + 50ull) {
            if (((frame_counter & multiframe_mask_) == (multiframe_id_ & multiframe_mask_))) {
                *tx_start_us = slot_start;
                return true;
            }
        }
        top_us += profile_->tdma_frame_duration_us;
        frame_counter = static_cast<uint8_t>((frame_counter + 1u) & 0x1Fu);
    }
    return false;
}

uint32_t TdmaSyncState::slot_budget_us() const {
    return slot_budget_us_;
}

}  // namespace npr::rf
