#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "pr/ax25/fcs.hpp"
#include "pr/ax25/frame_decoder.hpp"
#include "pr/limits.hpp"
#include "pr/tests/ax25_test_utils.hpp"
#include "pr/tests/hdlc_test_utils.hpp"

namespace {
using prf::pr::tests::ax25_utils::with_fcs;

}  // namespace

TEST_CASE("AX25 frame decoder emits valid raw frame without FCS", "[pr][ax25]") {
    prf::pr::ax25::FrameDecoder decoder;
    decoder.reset();

    const std::vector<std::uint8_t> payload = {0xA2U, 0xA6U, 0xA8U, 0x40U, 0x40U, 0x40U, 0x60U, 0x03U, 0xF0U, 0x48U};
    const auto wire_bytes = with_fcs(payload);
    const auto levels = prf::pr::tests::hdlc_utils::build_hdlc_frame_levels(wire_bytes);
    for (const bool level : levels) {
        decoder.process_level_bit(level);
    }

    prf::pr::ax25::RawFrame frame{};
    REQUIRE(decoder.pop_frame(&frame));
    REQUIRE(frame.length == payload.size());
    for (std::size_t i = 0U; i < payload.size(); ++i) {
        REQUIRE(frame.bytes[i] == payload[i]);
    }
    REQUIRE_FALSE(decoder.pop_frame(&frame));

    const auto stats = decoder.stats();
    REQUIRE(stats.frames_seen == 1U);
    REQUIRE(stats.frames_valid == 1U);
    REQUIRE(stats.frames_invalid_fcs == 0U);
}

TEST_CASE("AX25 frame decoder rejects bad FCS and too-short frames", "[pr][ax25]") {
    prf::pr::ax25::FrameDecoder decoder;
    decoder.reset();

    const std::vector<std::uint8_t> payload = {0x01U, 0x02U, 0x03U, 0x04U};
    auto bad_fcs = with_fcs(payload);
    bad_fcs.back() ^= 0x55U;

    const auto bad_levels = prf::pr::tests::hdlc_utils::build_hdlc_frame_levels(bad_fcs);
    for (const bool level : bad_levels) {
        decoder.process_level_bit(level);
    }

    const std::vector<std::uint8_t> too_short = {0xAAU, 0x55U};
    const auto short_levels = prf::pr::tests::hdlc_utils::build_hdlc_frame_levels(too_short);
    for (const bool level : short_levels) {
        decoder.process_level_bit(level);
    }

    prf::pr::ax25::RawFrame frame{};
    REQUIRE_FALSE(decoder.pop_frame(&frame));

    const auto stats = decoder.stats();
    REQUIRE(stats.frames_seen == 2U);
    REQUIRE(stats.frames_valid == 0U);
    REQUIRE(stats.frames_invalid_fcs == 1U);
    REQUIRE(stats.frames_too_short == 1U);
}

TEST_CASE("AX25 frame decoder drops too-long wire frames", "[pr][ax25]") {
    prf::pr::ax25::FrameDecoder decoder;
    decoder.reset();

    std::vector<std::uint8_t> oversized_payload(prf::pr::kMaxFrameBytes + 1U, 0x55U);
    const auto oversized_wire = with_fcs(oversized_payload);
    REQUIRE(oversized_wire.size() > prf::pr::kMaxFrameBytesWithFcs);

    const auto levels = prf::pr::tests::hdlc_utils::build_hdlc_frame_levels(oversized_wire);
    for (const bool level : levels) {
        decoder.process_level_bit(level);
    }

    prf::pr::ax25::RawFrame frame{};
    REQUIRE_FALSE(decoder.pop_frame(&frame));

    const auto stats = decoder.stats();
    REQUIRE(stats.frames_seen == 0U);
    REQUIRE(stats.frames_valid == 0U);
}

TEST_CASE("AX25 frame decoder output queue overflows when consumer is too slow", "[pr][ax25]") {
    prf::pr::ax25::FrameDecoder decoder;
    decoder.reset();

    const std::vector<std::uint8_t> payload = {0x10U, 0x20U, 0x30U, 0x40U, 0x50U};
    const auto wire = with_fcs(payload);
    const auto levels = prf::pr::tests::hdlc_utils::build_hdlc_frame_levels(wire);

    for (std::size_t i = 0U; i < 10U; ++i) {
        for (const bool level : levels) {
            decoder.process_level_bit(level);
        }
    }

    std::size_t popped_frames = 0U;
    prf::pr::ax25::RawFrame frame{};
    while (decoder.pop_frame(&frame)) {
        REQUIRE(frame.length == payload.size());
        for (std::size_t i = 0U; i < payload.size(); ++i) {
            REQUIRE(frame.bytes[i] == payload[i]);
        }
        ++popped_frames;
    }

    const auto stats = decoder.stats();
    REQUIRE(stats.frames_seen == 10U);
    REQUIRE(stats.frames_valid == 8U);
    REQUIRE(stats.output_overflow == 2U);
    REQUIRE(popped_frames == 8U);
}
