#include "pr/afsk/decoder.hpp"

#include <array>
#include <cstdlib>

namespace prf::pr {

namespace {

/**
 * @brief Precomputed Goertzel recurrence coefficients in Q14.
 *
 * Goertzel recursion uses:
 * `s[n] = x[n] + 2*cos(omega)*s[n-1] - s[n-2]`,
 * where `omega = 2*pi*f/fs`.
 *
 * In this implementation we store `2*cos(omega)` in fixed-point Q14:
 * `coeff_q14 = round(2*cos(2*pi*f/fs) * 2^14)`.
 *
 * Why a table:
 * - avoids floating-point in the decode hot path,
 * - keeps deterministic behavior across toolchains,
 * - allows explicit support policy for sample rates used by firmware/tests.
 *
 * Current entries:
 * - fs=48000 Hz:
 *   - mark 1200 Hz: `round(2*cos(2*pi*1200/48000)*16384)=32365`
 *   - space 2200 Hz: `round(2*cos(2*pi*2200/48000)*16384)=31419`
 * - fs=44100 Hz:
 *   - mark 1200 Hz: `32290`
 *   - space 2200 Hz: `31171`
 *
 * If a new sample rate is introduced, add a new row computed by the same
 * formula and keep the values documented here.
 */
struct ToneCoeffTableEntry final {
    std::uint32_t sample_rate_hz;
    std::int32_t mark_q14;
    std::int32_t space_q14;
};

constexpr std::array<ToneCoeffTableEntry, 2U> kToneCoeffTable{{
    {48000U, 32365, 31419},
    {44100U, 32290, 31171},
}};

std::int64_t symbol_energy(const std::span<const std::int16_t> samples) {
    std::int64_t energy = 0;
    for (const std::int16_t sample : samples) {
        energy += std::llabs(static_cast<long long>(sample));
    }
    return energy;
}

}  // namespace

Afsk1200Decoder::Afsk1200Decoder() {
    (void)set_tone_coefficients_for_sample_rate(sample_rate_hz_);
    quality_.carrier_threshold_abs = carrier_threshold_abs();
}

void Afsk1200Decoder::reset() {
    sample_index_ = 0U;
    phase_locked_ = false;
    startup_discard_samples_ = 0U;
    startup_active_detected_ = false;
    startup_candidate_run_ = 0U;
    phase_buffer_count_ = 0U;
    symbol_window_.fill(0);
    symbol_window_count_ = 0U;
    symbol_phase_acc_ = 0U;
    noise_abs_ema_q8_ = 0U;
    noise_abs_ema_initialized_ = false;
    output_bits_.clear();
    quality_ = {};
    quality_.carrier_threshold_abs = carrier_threshold_abs();
    decision_margin_acc_q12_ = 0U;
}

bool Afsk1200Decoder::set_mode(const PacketRadioMode mode) {
    if (mode != PacketRadioMode::kAfsk1200) {
        enabled_ = false;
        mode_ = mode;
        reset();
        return false;
    }

    mode_ = mode;
    enabled_ = true;
    reset();
    return true;
}

bool Afsk1200Decoder::set_tone_coefficients_for_sample_rate(const std::uint32_t sample_rate_hz) {
    for (const auto& entry : kToneCoeffTable) {
        if (entry.sample_rate_hz == sample_rate_hz) {
            mark_coeff_q14_ = entry.mark_q14;
            space_coeff_q14_ = entry.space_q14;
            return true;
        }
    }
    return false;
}

bool Afsk1200Decoder::set_sample_rate(const std::uint32_t sample_rate_hz) {
    if (sample_rate_hz == 0U) {
        return false;
    }
    if (!set_tone_coefficients_for_sample_rate(sample_rate_hz)) {
        return false;
    }

    sample_rate_hz_ = sample_rate_hz;
    reset();
    return true;
}

std::uint32_t Afsk1200Decoder::sample_rate() const {
    return sample_rate_hz_;
}

PacketRadioMode Afsk1200Decoder::mode() const {
    return mode_;
}

RxQualityStats Afsk1200Decoder::quality_stats() const {
    RxQualityStats out = quality_;
    out.carrier_threshold_abs = carrier_threshold_abs();
    out.noise_floor_abs = noise_abs_ema_q8_ >> 8U;
    out.carrier_detected = startup_active_detected_ || phase_locked_;
    out.clipping_detected = (out.clipped_samples > 0U);
    out.signal_too_weak =
        (out.total_samples >= static_cast<std::uint64_t>(sample_rate_hz_ / 4U)) &&
        (out.decoded_symbols == 0U) &&
        (out.peak_abs_sample < 1200U);
    if (out.decoded_symbols > 0U) {
        out.average_decision_margin_q12 =
            static_cast<std::uint32_t>(decision_margin_acc_q12_ / out.decoded_symbols);
    } else {
        out.average_decision_margin_q12 = 0U;
    }
    return out;
}

void Afsk1200Decoder::update_input_quality(const std::int16_t sample) {
    const std::uint32_t abs_sample = static_cast<std::uint32_t>(std::abs(static_cast<int>(sample)));
    ++quality_.total_samples;
    if (abs_sample > quality_.peak_abs_sample) {
        quality_.peak_abs_sample = static_cast<std::uint16_t>(abs_sample);
    }
    if (abs_sample >= kClipAbs) {
        ++quality_.clipped_samples;
    }
    if (abs_sample <= kNearSilenceAbs) {
        ++quality_.near_silence_samples;
    }
}

std::uint32_t Afsk1200Decoder::carrier_threshold_abs() const {
    const std::uint32_t noise_floor = noise_abs_ema_q8_ >> 8U;
    const std::uint32_t adaptive = noise_floor * kCarrierDetectNoiseMul + kCarrierDetectOffset;
    return (adaptive > static_cast<std::uint32_t>(kCarrierDetectMinAbs))
               ? adaptive
               : static_cast<std::uint32_t>(kCarrierDetectMinAbs);
}

void Afsk1200Decoder::process_sample(const std::int16_t sample) {
    if (!enabled_) {
        return;
    }

    update_input_quality(sample);
    ++sample_index_;

    if (!phase_locked_) {
        const std::uint32_t abs_sample = static_cast<std::uint32_t>(std::abs(static_cast<int>(sample)));
        if (!noise_abs_ema_initialized_) {
            noise_abs_ema_q8_ = abs_sample << 8U;
            noise_abs_ema_initialized_ = true;
        }

        if (!startup_active_detected_) {
            const std::uint32_t threshold = carrier_threshold_abs();
            if (abs_sample >= threshold) {
                ++startup_candidate_run_;
            } else {
                startup_candidate_run_ = 0U;
                const std::uint32_t target_q8 = abs_sample << 8U;
                const std::int32_t delta =
                    static_cast<std::int32_t>(target_q8) - static_cast<std::int32_t>(noise_abs_ema_q8_);
                noise_abs_ema_q8_ = static_cast<std::uint32_t>(
                    static_cast<std::int32_t>(noise_abs_ema_q8_) + (delta >> kNoiseEmaShift));
            }
            if (startup_candidate_run_ < kCarrierDetectConsecutive) {
                return;
            }
            startup_active_detected_ = true;
            startup_candidate_run_ = 0U;
            phase_buffer_count_ = 0U;
        }

        if (phase_buffer_count_ < kPhaseSearchSamples) {
            phase_buffer_[phase_buffer_count_] = sample;
            ++phase_buffer_count_;
        }
        if (phase_buffer_count_ >= kPhaseSearchSamples) {
            lock_phase_and_replay();
        }
        return;
    }

    decode_locked_sample(sample);
}

void Afsk1200Decoder::process_block(const std::span<const std::int16_t> samples) {
    for (const std::int16_t sample : samples) {
        process_sample(sample);
    }
}

bool Afsk1200Decoder::pop_bit(bool* out_bit) {
    return output_bits_.pop(out_bit);
}

std::size_t Afsk1200Decoder::pending_bits() const {
    return output_bits_.size();
}

void Afsk1200Decoder::lock_phase_and_replay() {
    const std::size_t phase_candidates = (sample_rate_hz_ + (kBaud - 1U)) / kBaud;

    std::uint64_t best_score_q20 = 0U;
    std::size_t best_phase = 0U;

    for (std::size_t phase = 0U; phase < phase_candidates; ++phase) {
        std::uint64_t score_sum_q20 = 0U;
        std::size_t windows = 0U;
        std::size_t symbol_count = 0U;
        std::uint32_t symbol_phase_acc = 0U;
        std::array<std::int16_t, kMaxSymbolSamples> candidate_symbol{};
        std::size_t candidate_symbol_len = 0U;

        for (std::size_t i = phase; i < phase_buffer_count_; ++i) {
            if (candidate_symbol_len < candidate_symbol.size()) {
                candidate_symbol[candidate_symbol_len] = phase_buffer_[i];
                ++candidate_symbol_len;
            }

            symbol_phase_acc += kBaud;
            if (symbol_phase_acc < sample_rate_hz_) {
                continue;
            }
            symbol_phase_acc -= sample_rate_hz_;

            const auto symbol = std::span<const std::int16_t>(candidate_symbol.data(), candidate_symbol_len);
            if (symbol_energy(symbol) >=
                static_cast<std::int64_t>(candidate_symbol_len) * kActiveEnergyThresholdPerSample) {
                const std::uint64_t mark_power = goertzel_power(symbol, mark_coeff_q14_);
                const std::uint64_t space_power = goertzel_power(symbol, space_coeff_q14_);
                const std::uint64_t sum_power = mark_power + space_power + 1U;
                const std::uint64_t diff_power = (mark_power > space_power)
                                                     ? (mark_power - space_power)
                                                     : (space_power - mark_power);
                score_sum_q20 += (diff_power << 20U) / sum_power;
                ++windows;
            }

            ++symbol_count;
            candidate_symbol_len = 0U;
            if (symbol_count >= 48U) {
                break;
            }
        }

        if (windows == 0U) {
            continue;
        }
        const std::uint64_t phase_score_q20 = score_sum_q20 / windows;
        if (phase_score_q20 > best_score_q20) {
            best_score_q20 = phase_score_q20;
            best_phase = phase;
        }
    }

    startup_discard_samples_ = best_phase;
    phase_locked_ = true;

    for (std::size_t i = 0U; i < phase_buffer_count_; ++i) {
        decode_locked_sample(phase_buffer_[i]);
    }
}

void Afsk1200Decoder::decode_symbol_window(const std::span<const std::int16_t> symbol) {
    if (symbol_energy(symbol) <
        static_cast<std::int64_t>(symbol.size()) * kActiveEnergyThresholdPerSample) {
        ++quality_.low_energy_symbols;
        return;
    }

    const std::uint64_t mark_power = goertzel_power(symbol, mark_coeff_q14_);
    const std::uint64_t space_power = goertzel_power(symbol, space_coeff_q14_);
    const std::uint64_t sum_power = mark_power + space_power + 1U;
    const std::uint64_t diff_power = (mark_power > space_power)
                                         ? (mark_power - space_power)
                                         : (space_power - mark_power);
    decision_margin_acc_q12_ += (diff_power << 12U) / sum_power;
    ++quality_.decoded_symbols;
    const bool bit = mark_power >= space_power;
    (void)output_bits_.push(bit);
}

void Afsk1200Decoder::decode_locked_sample(const std::int16_t sample) {
    if (startup_discard_samples_ > 0U) {
        --startup_discard_samples_;
        return;
    }

    if (symbol_window_count_ < symbol_window_.size()) {
        symbol_window_[symbol_window_count_] = sample;
        ++symbol_window_count_;
    }

    symbol_phase_acc_ += kBaud;
    if (symbol_phase_acc_ >= sample_rate_hz_) {
        symbol_phase_acc_ -= sample_rate_hz_;
        if (symbol_window_count_ > 0U) {
            decode_symbol_window(std::span<const std::int16_t>(symbol_window_.data(), symbol_window_count_));
        }
        symbol_window_count_ = 0U;
    }
}

std::uint64_t Afsk1200Decoder::goertzel_power(
    const std::span<const std::int16_t> samples,
    const std::int32_t coeff_q14) {
    std::int64_t s_prev = 0;
    std::int64_t s_prev2 = 0;

    for (const std::int16_t sample : samples) {
        const std::int64_t s = static_cast<std::int64_t>(sample) +
                               ((static_cast<std::int64_t>(coeff_q14) * s_prev) >> kCoeffQShift) -
                               s_prev2;
        s_prev2 = s_prev;
        s_prev = s;
    }

    const std::int64_t term1 = s_prev * s_prev;
    const std::int64_t term2 = s_prev2 * s_prev2;
    const std::int64_t term3 =
        (static_cast<std::int64_t>(coeff_q14) * s_prev * s_prev2) >> kCoeffQShift;
    return static_cast<std::uint64_t>(term1 + term2 - term3);
}

}  // namespace prf::pr
