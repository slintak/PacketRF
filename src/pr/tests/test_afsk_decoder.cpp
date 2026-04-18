#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "pr/afsk/decoder.hpp"

namespace {

constexpr std::size_t kSymbolSamples = 40U;

std::vector<std::int16_t> synthesize_afsk_symbol_stream(const std::vector<bool>& bits, const std::size_t pad_samples) {
    std::vector<std::int16_t> out;
    out.reserve(pad_samples + bits.size() * kSymbolSamples);

    out.insert(out.end(), pad_samples, 0);

    const double sample_rate = 48000.0;
    double phase_mark = 0.0;
    double phase_space = 0.0;
    const double step_mark = 2.0 * 3.14159265358979323846 * 1200.0 / sample_rate;
    const double step_space = 2.0 * 3.14159265358979323846 * 2200.0 / sample_rate;

    for (const bool bit : bits) {
        const double step = bit ? step_mark : step_space;
        double& phase = bit ? phase_mark : phase_space;
        for (std::size_t i = 0; i < kSymbolSamples; ++i) {
            const double value = std::sin(phase) * 14000.0;
            phase += step;
            out.push_back(static_cast<std::int16_t>(value));
        }
    }

    return out;
}

std::vector<bool> drain_bits(prf::pr::Afsk1200Decoder& decoder) {
    std::vector<bool> bits;
    bool bit = false;
    while (decoder.pop_bit(&bit)) {
        bits.push_back(bit);
    }
    return bits;
}

bool contains_subsequence(const std::vector<bool>& haystack, const std::vector<bool>& needle) {
    if (needle.empty() || haystack.size() < needle.size()) {
        return false;
    }
    for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            if (haystack[i + j] != needle[j]) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("AFSK1200 decoder recovers symbol decisions from synthetic tones", "[pr][afsk]") {
    prf::pr::Afsk1200Decoder decoder;
    const std::vector<bool> probe = {
        true, true, false, true, false, false, true, false,
        true, false, true, true, false, true, false, false,
    };
    std::vector<bool> expected;
    expected.reserve(128U);
    for (std::size_t i = 0U; i < 7U; ++i) {
        expected.insert(expected.end(), probe.begin(), probe.end());
    }

    const auto samples = synthesize_afsk_symbol_stream(expected, 33U);
    decoder.process_block(samples);
    const auto recovered = drain_bits(decoder);

    REQUIRE_FALSE(recovered.empty());

    const bool direct_match = contains_subsequence(recovered, probe);
    std::vector<bool> inverted = probe;
    for (std::size_t i = 0U; i < inverted.size(); ++i) {
        inverted[i] = !inverted[i];
    }
    const bool inverted_match = contains_subsequence(recovered, inverted);
    REQUIRE((direct_match || inverted_match));
}

TEST_CASE("AFSK1200 decoder rejects unsupported mode", "[pr][afsk]") {
    prf::pr::Afsk1200Decoder decoder;
    REQUIRE_FALSE(decoder.set_mode(prf::pr::PacketRadioMode::kG3ruh9600));
}

TEST_CASE("AFSK1200 decoder reports clipping and weak-signal quality stats", "[pr][afsk]") {
    prf::pr::Afsk1200Decoder decoder;

    std::vector<std::int16_t> clipped(128U, static_cast<std::int16_t>(32767));
    decoder.process_block(clipped);
    const auto clipped_stats = decoder.quality_stats();
    REQUIRE(clipped_stats.total_samples == clipped.size());
    REQUIRE(clipped_stats.clipped_samples > 0U);
    REQUIRE(clipped_stats.clipping_detected);

    decoder.reset();
    std::vector<std::int16_t> weak(20000U, static_cast<std::int16_t>(30));
    decoder.process_block(weak);
    const auto weak_stats = decoder.quality_stats();
    REQUIRE(weak_stats.total_samples == weak.size());
    REQUIRE(weak_stats.decoded_symbols == 0U);
    REQUIRE(weak_stats.signal_too_weak);
}

TEST_CASE("AFSK1200 adaptive carrier detect requires sustained above-threshold run", "[pr][afsk]") {
    prf::pr::Afsk1200Decoder decoder;

    std::vector<std::int16_t> preamble(2048U, static_cast<std::int16_t>(0));
    decoder.process_block(preamble);
    REQUIRE_FALSE(decoder.quality_stats().carrier_detected);

    std::vector<std::int16_t> short_burst(7U, static_cast<std::int16_t>(1200));
    decoder.process_block(short_burst);
    REQUIRE_FALSE(decoder.quality_stats().carrier_detected);

    decoder.process_sample(static_cast<std::int16_t>(1200));
    REQUIRE(decoder.quality_stats().carrier_detected);
}

TEST_CASE("AFSK1200 adaptive carrier threshold tracks noise floor", "[pr][afsk]") {
    prf::pr::Afsk1200Decoder decoder;

    std::vector<std::int16_t> noisy_idle;
    noisy_idle.reserve(4096U);
    for (std::size_t i = 0U; i < 4096U; ++i) {
        noisy_idle.push_back((i & 1U) == 0U ? static_cast<std::int16_t>(420) : static_cast<std::int16_t>(-420));
    }
    decoder.process_block(noisy_idle);
    auto stats = decoder.quality_stats();
    REQUIRE(stats.noise_floor_abs >= 300U);
    REQUIRE(stats.carrier_threshold_abs >= 1200U);
    REQUIRE_FALSE(stats.carrier_detected);

    std::vector<std::int16_t> below_threshold(32U, static_cast<std::int16_t>(900));
    decoder.process_block(below_threshold);
    REQUIRE_FALSE(decoder.quality_stats().carrier_detected);

    std::vector<std::int16_t> strong_burst(8U, static_cast<std::int16_t>(5000));
    decoder.process_block(strong_burst);
    REQUIRE(decoder.quality_stats().carrier_detected);
}
