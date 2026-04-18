#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_tostring.hpp>

#include "pr/afsk/decoder.hpp"
#include "pr/tests/wav_reader.hpp"
#include "pr/tests/vector_test_utils.hpp"

namespace {

using prf::pr::tests::vector_utils::drain_bits;
using prf::pr::tests::vector_utils::from_hex;
using prf::pr::tests::vector_utils::json_string;
using prf::pr::tests::vector_utils::nrzi_decode;
using prf::pr::tests::vector_utils::read_text_file;
using prf::pr::tests::vector_utils::try_extract_matching_frame;

std::string bit_preview(const std::vector<bool>& bits, const std::size_t max_count) {
    std::string out;
    const std::size_t count = std::min(max_count, bits.size());
    out.reserve(count);
    for (std::size_t i = 0U; i < count; ++i) {
        out.push_back(bits[i] ? '1' : '0');
    }
    return out;
}

bool has_flag_pattern(const std::vector<bool>& bits) {
    constexpr std::array<bool, 8U> kFlag = {false, true, true, true, true, true, true, false};
    if (bits.size() < kFlag.size()) {
        return false;
    }
    for (std::size_t i = 0U; i + kFlag.size() <= bits.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0U; j < kFlag.size(); ++j) {
            if (bits[i + j] != kFlag[j]) {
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

TEST_CASE("AFSK1200 golden vectors reconstruct expected AX.25 frame payload", "[pr][afsk][vectors]") {
#ifdef FW_PACKET_RADIO_VECTORS_DIR
    const std::filesystem::path vectors_dir = FW_PACKET_RADIO_VECTORS_DIR;
#else
    const std::filesystem::path vectors_dir = "build-host-tests/testdata/packet_radio_vectors";
#endif

    INFO("vector directory: " << vectors_dir.string());
    REQUIRE(std::filesystem::exists(vectors_dir));

    std::vector<std::filesystem::path> wav_files;
    for (const auto& entry : std::filesystem::directory_iterator(vectors_dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".wav") {
            wav_files.push_back(entry.path());
        }
    }
    std::sort(wav_files.begin(), wav_files.end());

    REQUIRE_FALSE(wav_files.empty());

    std::size_t decoded_vectors = 0U;
    std::size_t skipped_vectors = 0U;
    prf::pr::Afsk1200Decoder decoder;

    for (const auto& wav_path : wav_files) {
        const auto json_path = wav_path.parent_path() / (wav_path.stem().string() + ".json");
        REQUIRE(std::filesystem::exists(json_path));

        const std::string json = read_text_file(json_path);
        const std::string mode = json_string(json, "mode");
        const std::vector<std::uint8_t> expected_frame = from_hex(json_string(json, "frame_hex"));

        if (mode != "1200") {
            ++skipped_vectors;
            continue;
        }

        const auto wav = prf::pr::tests::read_wav_pcm16_mono(wav_path.string());
        REQUIRE(decoder.set_sample_rate(wav.sample_rate_hz));

        decoder.reset();
        decoder.process_block(wav.samples);
        const auto recovered_bits = drain_bits(decoder);

        INFO("vector=" << wav_path.filename().string());
        INFO("recovered_bits=" << recovered_bits.size());
        INFO("expected_frame_bytes=" << expected_frame.size());
        INFO("actual_preview=" << bit_preview(recovered_bits, 128U));

        REQUIRE_FALSE(recovered_bits.empty());
        const bool flag_present =
            has_flag_pattern(recovered_bits) ||
            has_flag_pattern(nrzi_decode(recovered_bits, false)) ||
            has_flag_pattern(nrzi_decode(recovered_bits, true));
        REQUIRE(flag_present);

        REQUIRE(try_extract_matching_frame(recovered_bits, expected_frame));
        ++decoded_vectors;
    }

    INFO("decoded_vectors=" << decoded_vectors);
    INFO("skipped_non_1200_vectors=" << skipped_vectors);
    REQUIRE(decoded_vectors > 0U);
}
