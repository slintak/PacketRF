#pragma once

#include <cstddef>
#include <cstdint>

namespace npr::rf {

/// Logical modulation family used by the NPR profile.
enum class ModulationClass : uint8_t {
    Gfsk = 0,
};

/// Immutable timing/radio constants for one NPR modulation id.
/// Shared by MAC planning, PHY timing and SI4463 configuration.
struct RadioProfile final {
    /// NPR modulation id used in signaling and selection.
    uint8_t modulation_id;
    /// Human-readable profile name (typically numeric text id).
    const char* name;
    ModulationClass modulation_class;
    /// Approximate on-air symbol rate used for diagnostics and estimates.
    uint32_t approx_symbol_rate_bps;
    /// One full TDMA frame duration.
    uint32_t tdma_frame_duration_us;
    /// Duration of 8 TDMA frames (for multiframe allocation filters).
    uint32_t tdma_multiframe_x8_duration_us;
    /// Duration of one regular microslot.
    uint32_t microslot_duration_us;
    /// Duration of reduced microslot used by NPR slot budget model.
    uint32_t reduced_microslot_duration_us;
    /// Guard between adjacent slots.
    uint32_t interslot_margin_us;
    /// Recommended preamble range for this profile.
    uint8_t max_preamble_bytes;
    uint8_t min_preamble_bytes;
    /// Extra margin for RX/TX switching and command latency.
    uint32_t tx_rx_margin_us;
    /// Margin used for timing-advance feedback processing.
    uint32_t ta_margin_us;
    /// Approximate byte transmit duration used by estimators.
    uint32_t approx_byte_duration_us;
    /// Legacy NPR slot-fit decision preamble component (`CONF_preamble_duration_for_decide`).
    uint32_t tx_decide_preamble_us;
    /// Extra first-frame preamble overhead in burst (`CONF_additional_preamble`).
    uint32_t tx_first_frame_extra_us;
    // Delay between MODEM sync-detect IRQ and effective TDMA TOP reference for this profile.
    uint32_t rx_sync_to_top_us;
    /// Pointer to SI4463 config blob for this profile.
    const uint8_t* si4463_config;
    /// Size of @p si4463_config in bytes.
    size_t si4463_config_size;
};

}  // namespace npr::rf
