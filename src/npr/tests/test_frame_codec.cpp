#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "npr/common/frame_codec.hpp"

TEST_CASE("frame_codec.parity_helpers") {
    const uint8_t raw = 0x35u;
    const uint8_t with_parity = npr::rf::NprFrameCodec::with_even_parity_7bit(raw);
    REQUIRE((with_parity & 0x7Fu) == (raw & 0x7Fu));
    REQUIRE(npr::rf::NprFrameCodec::has_even_parity(with_parity));

    const uint8_t broken = static_cast<uint8_t>(with_parity ^ 0x80u);
    REQUIRE_FALSE(npr::rf::NprFrameCodec::has_even_parity(broken));
}

TEST_CASE("frame_codec.validate_header_bytes") {
    npr::rf::NprFrameCodec codec{};
    const uint8_t tdma = npr::rf::NprFrameCodec::with_even_parity_7bit(0x21u);
    const uint8_t client = npr::rf::NprFrameCodec::with_even_parity_7bit(0x7Eu);
    REQUIRE(codec.validate_header_bytes(tdma, client));
    REQUIRE_FALSE(codec.validate_header_bytes(static_cast<uint8_t>(tdma ^ 0x80u), client));
    REQUIRE_FALSE(codec.validate_header_bytes(tdma, static_cast<uint8_t>(client ^ 0x80u)));
}

TEST_CASE("frame_codec.fec_roundtrip_with_padding") {
    npr::rf::NprFrameCodec codec{};
    const std::array<uint8_t, 7u> input = {0x10u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x77u};
    std::array<uint8_t, 64u> encoded{};
    size_t encoded_size = 0u;
    REQUIRE(codec.encode(input.data(), input.size(), encoded.data(), encoded.size(), &encoded_size));
    REQUIRE(encoded_size == npr::rf::NprFrameCodec::encoded_size(input.size()));

    std::array<uint8_t, 64u> decoded{};
    const auto res = codec.decode(encoded.data(), encoded_size, decoded.data(), decoded.size());
    REQUIRE(res.ok);
    REQUIRE(res.block_error_count == 0u);
    REQUIRE(res.decoded_size == 9u);
    for (size_t i = 0; i < input.size(); ++i) {
        REQUIRE(decoded[i] == input[i]);
    }
    REQUIRE(decoded[7] == 0u);
    REQUIRE(decoded[8] == 0u);
}

TEST_CASE("frame_codec.fec_single_field_error_corrected") {
    npr::rf::NprFrameCodec codec{};
    const std::array<uint8_t, 9u> input = {0xA0u, 0xA1u, 0xA2u, 0xB0u, 0xB1u, 0xB2u, 0xC0u, 0xC1u, 0xC2u};
    std::array<uint8_t, 64u> encoded{};
    size_t encoded_size = 0u;
    REQUIRE(codec.encode(input.data(), input.size(), encoded.data(), encoded.size(), &encoded_size));

    encoded[0] ^= 0x01u;

    std::array<uint8_t, 64u> decoded{};
    const auto res = codec.decode(encoded.data(), encoded_size, decoded.data(), decoded.size());
    REQUIRE(res.ok);
    REQUIRE(res.block_error_count == 1u);
    REQUIRE(res.decoded_size == input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        REQUIRE(decoded[i] == input[i]);
    }
}

TEST_CASE("frame_codec.fec_two_field_errors_rejected") {
    npr::rf::NprFrameCodec codec{};
    const std::array<uint8_t, 9u> input = {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u};
    std::array<uint8_t, 64u> encoded{};
    size_t encoded_size = 0u;
    REQUIRE(codec.encode(input.data(), input.size(), encoded.data(), encoded.size(), &encoded_size));

    const size_t single_block_plus_crc = encoded_size / 4u;
    encoded[0] ^= 0x01u;
    encoded[single_block_plus_crc] ^= 0x01u;

    std::array<uint8_t, 64u> decoded{};
    const auto res = codec.decode(encoded.data(), encoded_size, decoded.data(), decoded.size());
    REQUIRE_FALSE(res.ok);
    REQUIRE(res.block_error_count >= 2u);
    REQUIRE(res.decoded_size == 0u);
}

TEST_CASE("frame_codec.fec_encoded_size_boundaries") {
    REQUIRE(npr::rf::NprFrameCodec::encoded_size(0u) == 0u);
    REQUIRE(npr::rf::NprFrameCodec::encoded_size(1u) == 8u);
    REQUIRE(npr::rf::NprFrameCodec::encoded_size(3u) == 8u);
    REQUIRE(npr::rf::NprFrameCodec::encoded_size(4u) == 12u);
}

TEST_CASE("frame_codec.fec_encode_invalid_arguments") {
    npr::rf::NprFrameCodec codec{};
    const uint8_t input[3] = {1u, 2u, 3u};
    uint8_t output[16]{};
    size_t out_size = 0u;

    REQUIRE_FALSE(codec.encode(nullptr, 3u, output, sizeof(output), &out_size));
    REQUIRE_FALSE(codec.encode(input, 0u, output, sizeof(output), &out_size));
    REQUIRE_FALSE(codec.encode(input, 3u, nullptr, sizeof(output), &out_size));
    REQUIRE_FALSE(codec.encode(input, 3u, output, sizeof(output), nullptr));
    REQUIRE_FALSE(codec.encode(input, 3u, output, 0u, &out_size));
}

TEST_CASE("frame_codec.fec_decode_invalid_shapes") {
    npr::rf::NprFrameCodec codec{};
    uint8_t out[16]{};
    const uint8_t in_short[4] = {0u, 0u, 0u, 0u};
    const uint8_t in_bad_mod[10] = {0u};

    const auto res_short = codec.decode(in_short, sizeof(in_short), out, sizeof(out));
    REQUIRE_FALSE(res_short.ok);
    REQUIRE(res_short.decoded_size == 0u);

    const auto res_bad_mod = codec.decode(in_bad_mod, sizeof(in_bad_mod), out, sizeof(out));
    REQUIRE_FALSE(res_bad_mod.ok);
    REQUIRE(res_bad_mod.decoded_size == 0u);
}

TEST_CASE("frame_codec.fec_decode_output_too_small") {
    npr::rf::NprFrameCodec codec{};
    const uint8_t input[6] = {1u, 2u, 3u, 4u, 5u, 6u};
    std::array<uint8_t, 32u> encoded{};
    size_t encoded_size = 0u;
    REQUIRE(codec.encode(input, sizeof(input), encoded.data(), encoded.size(), &encoded_size));

    // decoded_size = 3 * (encoded_size/4 - 1). For 6 bytes input this is 6.
    std::array<uint8_t, 5u> too_small{};
    const auto res = codec.decode(encoded.data(), encoded_size, too_small.data(), too_small.size());
    REQUIRE_FALSE(res.ok);
    REQUIRE(res.decoded_size == 0u);
}

TEST_CASE("frame_codec.fec_two_bit_same_field_alias_is_undetected") {
    npr::rf::NprFrameCodec codec{};
    std::array<uint8_t, 255u> input{};
    for (size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<uint8_t>(i & 0xFFu);
    }

    std::array<uint8_t, 512u> encoded{};
    size_t encoded_size = 0u;
    REQUIRE(codec.encode(input.data(), input.size(), encoded.data(), encoded.size(), &encoded_size));

    const size_t single_block_plus_crc = encoded_size / 4u;
    REQUIRE(single_block_plus_crc > 40u);
    const size_t field2_start = single_block_plus_crc;

    // Two same-bit flips in the same field preserve XOR CRC parity in that field.
    encoded[field2_start + 10u] ^= 0x04u;
    encoded[field2_start + 31u] ^= 0x04u;

    std::array<uint8_t, 512u> decoded{};
    const auto res = codec.decode(encoded.data(), encoded_size, decoded.data(), decoded.size());
    REQUIRE(res.ok);
    REQUIRE(res.block_error_count == 0u);
    REQUIRE(res.decoded_size == input.size());

    size_t diff_count = 0u;
    for (size_t i = 0; i < input.size(); ++i) {
        if (decoded[i] != input[i]) {
            ++diff_count;
        }
    }
    REQUIRE(diff_count == 2u);
}

TEST_CASE("frame_codec.fec_field_clone_can_pass_crc_and_corrupt_payload") {
    npr::rf::NprFrameCodec codec{};
    std::array<uint8_t, 255u> input{};
    // Build payload in NPR IPv4-segment layout: [cid, proto, segmenter, IPv4...]
    input[0] = 0x00u;
    input[1] = 0x02u;
    input[2] = 0x00u;
    input[3] = 0x45u;  // IPv4 version/IHL marker
    for (size_t i = 4u; i < input.size(); ++i) {
        input[i] = static_cast<uint8_t>((0xA5u + i) & 0xFFu);
    }

    std::array<uint8_t, 512u> encoded{};
    size_t encoded_size = 0u;
    REQUIRE(codec.encode(input.data(), input.size(), encoded.data(), encoded.size(), &encoded_size));

    const size_t single_block_plus_crc = encoded_size / 4u;
    const size_t single_block = single_block_plus_crc - 1u;
    const size_t field1_start = 0u;
    const size_t field2_start = single_block_plus_crc;

    // Force field2 bytes to mirror field1 and re-seal field2 CRC.
    for (size_t i = 0; i < single_block; ++i) {
        encoded[field2_start + i] = encoded[field1_start + i];
    }
    uint8_t crc2 = 0u;
    for (size_t i = 0; i < single_block; ++i) {
        crc2 ^= encoded[field2_start + i];
    }
    encoded[field2_start + single_block] = crc2;

    std::array<uint8_t, 512u> decoded{};
    const auto res = codec.decode(encoded.data(), encoded_size, decoded.data(), decoded.size());
    REQUIRE(res.ok);
    REQUIRE(res.block_error_count == 0u);
    REQUIRE(res.decoded_size == input.size());

    // First field is intact.
    for (size_t i = 0u; i < single_block; ++i) {
        REQUIRE(decoded[i] == input[i]);
    }
    // Second field now contains cloned first-field bytes, i.e. deterministic corruption.
    bool any_diff = false;
    for (size_t i = single_block; i < (2u * single_block); ++i) {
        if (decoded[i] != input[i]) {
            any_diff = true;
            break;
        }
    }
    REQUIRE(any_diff);
}
