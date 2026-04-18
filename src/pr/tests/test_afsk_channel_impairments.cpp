#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "pr/afsk/decoder.hpp"
#include "pr/tests/wav_reader.hpp"
#include "pr/tests/vector_test_utils.hpp"

namespace {

using prf::pr::tests::vector_utils::drain_bits;
using prf::pr::tests::vector_utils::from_hex;
using prf::pr::tests::vector_utils::json_string;
using prf::pr::tests::vector_utils::read_text_file;
using prf::pr::tests::vector_utils::try_extract_matching_frame;

std::int16_t clamp_i16(const std::int32_t v) {
    if (v > 32767) {
        return 32767;
    }
    if (v < -32768) {
        return -32768;
    }
    return static_cast<std::int16_t>(v);
}

void add_deterministic_noise(std::vector<std::int16_t>& samples, const std::int32_t peak) {
    std::uint32_t state = 0xC0FFEE11U;
    for (std::int16_t& sample : samples) {
        state ^= state << 13U;
        state ^= state >> 17U;
        state ^= state << 5U;
        const std::int32_t noise = static_cast<std::int32_t>(state % static_cast<std::uint32_t>(2 * peak + 1)) - peak;
        sample = clamp_i16(static_cast<std::int32_t>(sample) + noise);
    }
}

void apply_echo(std::vector<std::int16_t>& samples, const std::size_t delay_samples, const std::int32_t gain_num, const std::int32_t gain_den) {
    std::vector<std::int16_t> source = samples;
    for (std::size_t i = delay_samples; i < samples.size(); ++i) {
        const std::int32_t echo = static_cast<std::int32_t>(source[i - delay_samples]) * gain_num / gain_den;
        samples[i] = clamp_i16(static_cast<std::int32_t>(samples[i]) + echo);
    }
}

void apply_soft_clipping(std::vector<std::int16_t>& samples, const std::int32_t threshold) {
    for (std::int16_t& sample : samples) {
        const std::int32_t sign = (sample < 0) ? -1 : 1;
        const std::int32_t abs_sample = std::abs(static_cast<int>(sample));
        if (abs_sample <= threshold) {
            continue;
        }
        const std::int32_t compressed = threshold + (abs_sample - threshold) / 4;
        sample = clamp_i16(sign * compressed);
    }
}

void apply_hard_clipping(std::vector<std::int16_t>& samples, const std::int32_t gain_num, const std::int32_t gain_den) {
    for (std::int16_t& sample : samples) {
        const std::int32_t scaled = static_cast<std::int32_t>(sample) * gain_num / gain_den;
        sample = clamp_i16(scaled);
    }
}

}  // namespace

TEST_CASE("AFSK1200 decoder tolerates basic channel impairments on golden vector", "[pr][afsk][channel]") {
#ifdef FW_PACKET_RADIO_VECTORS_DIR
    const std::filesystem::path vectors_dir = FW_PACKET_RADIO_VECTORS_DIR;
#else
    const std::filesystem::path vectors_dir = "build-host-tests/testdata/packet_radio_vectors";
#endif

    const std::filesystem::path wav_path = vectors_dir / "1200_hello.wav";
    const std::filesystem::path json_path = vectors_dir / "1200_hello.json";
    REQUIRE(std::filesystem::exists(wav_path));
    REQUIRE(std::filesystem::exists(json_path));

    const auto wav = prf::pr::tests::read_wav_pcm16_mono(wav_path.string());
    const auto expected_frame = from_hex(json_string(read_text_file(json_path), "frame_hex"));

    struct Scenario final {
        const char* name;
        void (*apply)(std::vector<std::int16_t>&);
        bool require_clipping;
    };

    auto none = [](std::vector<std::int16_t>&) {};
    auto noise = [](std::vector<std::int16_t>& s) { add_deterministic_noise(s, 850); };
    auto echo = [](std::vector<std::int16_t>& s) { apply_echo(s, 18U, 2, 5); };
    auto clip = [](std::vector<std::int16_t>& s) {
        apply_soft_clipping(s, 11000);
        apply_hard_clipping(s, 5, 2);
    };
    auto combo = [](std::vector<std::int16_t>& s) {
        add_deterministic_noise(s, 550);
        apply_echo(s, 16U, 1, 3);
        apply_soft_clipping(s, 12000);
    };

    const std::array<Scenario, 5U> scenarios{{
        {"clean", none, false},
        {"noise", noise, false},
        {"echo", echo, false},
        {"clip", clip, true},
        {"combo", combo, false},
    }};

    for (const auto& scenario : scenarios) {
        std::vector<std::int16_t> impaired = wav.samples;
        scenario.apply(impaired);

        prf::pr::Afsk1200Decoder decoder;
        REQUIRE(decoder.set_sample_rate(wav.sample_rate_hz));
        decoder.process_block(impaired);
        const auto bits = drain_bits(decoder);
        const auto stats = decoder.quality_stats();

        INFO("scenario=" << scenario.name);
        INFO("bits=" << bits.size());
        INFO("decoded_symbols=" << stats.decoded_symbols);
        INFO("decision_margin_q12=" << stats.average_decision_margin_q12);
        INFO("carrier_threshold_abs=" << stats.carrier_threshold_abs);

        REQUIRE(stats.carrier_detected);
        REQUIRE(stats.decoded_symbols > 200U);
        REQUIRE(try_extract_matching_frame(bits, expected_frame));
        if (scenario.require_clipping) {
            REQUIRE(stats.clipping_detected);
        }
    }
}
