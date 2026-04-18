#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "pr/afsk/bit_buffer.hpp"

/**
 * @file
 * @brief Streaming AFSK1200 receive decoder for packet-radio audio.
 */

namespace prf::pr {

/**
 * @namespace prf::pr
 * @brief Packet Radio transport namespace.
 *
 * Receivers and framing stages live here. The decoder in this file exposes
 * raw channel bits that are consumed by future NRZI/HDLC stages.
 */

/**
 * Runtime-selected packet radio receive mode.
 *
 * Phase 1 provides only AFSK1200 mode. Other modes are rejected until dedicated
 * modem implementations are added.
 */
enum class PacketRadioMode : std::uint8_t {
    kAfsk1200 = 0,
    kG3ruh9600 = 1,
};

/**
 * @brief Snapshot of receive input quality and demod confidence indicators.
 *
 * @details
 * Values are accumulated from the last reset and are intended for higher-layer
 * diagnostics and user-facing reporting.
 */
struct RxQualityStats final {
    std::uint64_t total_samples{0U};
    std::uint64_t clipped_samples{0U};
    std::uint64_t near_silence_samples{0U};
    std::uint64_t decoded_symbols{0U};
    std::uint64_t low_energy_symbols{0U};
    std::uint32_t average_decision_margin_q12{0U};
    std::uint16_t peak_abs_sample{0U};
    std::uint32_t noise_floor_abs{0U};
    std::uint32_t carrier_threshold_abs{0U};
    bool carrier_detected{false};
    bool clipping_detected{false};
    bool signal_too_weak{false};
};

/**
 * Streaming AFSK1200 decoder for PCM16 mono input.
 *
 * @details
 * Input samples are consumed incrementally. The decoder:
 * - accumulates startup samples to lock symbol phase,
 * - performs fixed-point Goertzel tone-energy comparison per recovered symbol,
 * - emits raw channel level bits (pre-NRZI, pre-HDLC deframing).
 *
 * Output bits intentionally preserve modem-level information so higher layers
 * can perform NRZI decode, flag hunting and bit destuffing without re-reading
 * audio.
 */
class Afsk1200Decoder final {
public:
    /**
     * @brief Construct decoder with default mode (`AFSK1200`) and 48 kHz setup.
     */
    Afsk1200Decoder();

    /**
     * @brief Reset all runtime state and clear pending output bits.
     *
     * Configuration (selected mode and sample rate) is preserved.
     */
    void reset();

    /**
     * @brief Select runtime modem mode.
     * @param mode Requested mode.
     * @return `true` if mode is supported by this decoder instance.
     *
     * Unsupported modes disable decode processing until a supported mode is set.
     */
    [[nodiscard]] bool set_mode(PacketRadioMode mode);

    /**
     * @brief Select input sample rate.
     * @param sample_rate_hz PCM sample rate in Hz.
     * @return `true` when supported tone coefficients are available.
     *
     * The decoder currently supports a fixed set of rates with precomputed
     * coefficients for deterministic integer DSP.
     */
    [[nodiscard]] bool set_sample_rate(std::uint32_t sample_rate_hz);

    /**
     * @brief Return currently configured sample rate.
     */
    [[nodiscard]] std::uint32_t sample_rate() const;

    /**
     * @brief Return currently configured runtime mode.
     */
    [[nodiscard]] PacketRadioMode mode() const;

    /**
     * @brief Feed one PCM16 sample into the streaming decode pipeline.
     */
    void process_sample(std::int16_t sample);

    /**
     * @brief Feed a contiguous block of PCM16 samples.
     */
    void process_block(std::span<const std::int16_t> samples);

    /**
     * @brief Pop one recovered raw channel bit.
     * @param[out] out_bit Destination for popped bit.
     * @return `true` if a bit was available.
     */
    [[nodiscard]] bool pop_bit(bool* out_bit);

    /**
     * @brief Return number of queued recovered bits.
     */
    [[nodiscard]] std::size_t pending_bits() const;

    /**
     * @brief Return current RX quality snapshot.
     */
    [[nodiscard]] RxQualityStats quality_stats() const;

private:
    /// Maximum sample count accepted in one symbol window.
    static constexpr std::size_t kMaxSymbolSamples = 64U;

    /// Startup buffer used for initial symbol-phase lock search.
    static constexpr std::size_t kPhaseSearchSamples = 512U;

    /// Minimum absolute-sample-energy per sample to treat a symbol as active.
    static constexpr std::int64_t kActiveEnergyThresholdPerSample = 200;

    /// Minimum absolute threshold for adaptive carrier entry.
    static constexpr std::int32_t kCarrierDetectMinAbs = 600;

    /// SNR multiplier for carrier-entry threshold (signal > noise*mul + offset).
    static constexpr std::uint32_t kCarrierDetectNoiseMul = 3U;

    /// Additional absolute margin over adaptive noise floor.
    static constexpr std::uint32_t kCarrierDetectOffset = 300U;

    /// Number of consecutive samples above threshold required for carrier entry.
    static constexpr std::uint32_t kCarrierDetectConsecutive = 8U;

    /// EMA smoothing factor for absolute-noise floor tracking.
    static constexpr std::uint32_t kNoiseEmaShift = 5U;

    /// Sample absolute level considered near-silence for diagnostics.
    static constexpr std::uint16_t kNearSilenceAbs = 200U;

    /// PCM16 clipping threshold for diagnostics.
    static constexpr std::uint16_t kClipAbs = 32760U;

    /// AFSK1200 symbol rate.
    static constexpr std::uint32_t kBaud = 1200U;

    /// Q format used for tone coefficients (`Q14`).
    static constexpr std::int32_t kCoeffQShift = 14;

    /**
     * @brief Find best startup symbol phase and replay buffered samples.
     */
    void lock_phase_and_replay();

    /**
     * @brief Classify one completed symbol window into mark/space bit.
     */
    void decode_symbol_window(std::span<const std::int16_t> symbol);

    /**
     * @brief Consume one sample when symbol phase has already been locked.
     */
    void decode_locked_sample(std::int16_t sample);

    /**
     * @brief Compute Goertzel bin power for one tone using fixed-point recursion.
     */
    [[nodiscard]] static std::uint64_t goertzel_power(std::span<const std::int16_t> samples, std::int32_t coeff_q14);

    /**
     * @brief Load precomputed tone coefficients for a supported sample rate.
     */
    [[nodiscard]] bool set_tone_coefficients_for_sample_rate(std::uint32_t sample_rate_hz);
    void update_input_quality(std::int16_t sample);
    [[nodiscard]] std::uint32_t carrier_threshold_abs() const;

    PacketRadioMode mode_{PacketRadioMode::kAfsk1200};
    bool enabled_{true};
    std::uint32_t sample_rate_hz_{48000U};

    std::int32_t mark_coeff_q14_{0};
    std::int32_t space_coeff_q14_{0};
    std::uint32_t symbol_phase_acc_{0U};

    std::size_t sample_index_{0U};
    bool phase_locked_{false};
    std::size_t startup_discard_samples_{0U};
    bool startup_active_detected_{false};
    std::uint32_t startup_candidate_run_{0U};
    std::uint32_t noise_abs_ema_q8_{0U};
    bool noise_abs_ema_initialized_{false};

    std::array<std::int16_t, kPhaseSearchSamples> phase_buffer_{};
    std::size_t phase_buffer_count_{0U};

    std::array<std::int16_t, kMaxSymbolSamples> symbol_window_{};
    std::size_t symbol_window_count_{0U};
    afsk::BitBuffer output_bits_{};

    RxQualityStats quality_{};
    std::uint64_t decision_margin_acc_q12_{0U};
};

}  // namespace prf::pr
