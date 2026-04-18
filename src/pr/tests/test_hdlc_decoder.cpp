#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "pr/hdlc/decoder.hpp"
#include "pr/tests/hdlc_test_utils.hpp"

namespace {

using prf::pr::tests::hdlc_utils::build_hdlc_frame_levels;
using prf::pr::tests::hdlc_utils::nrzi_encode;

std::vector<std::uint8_t> drain_bytes(prf::pr::hdlc::HdlcDecoder& decoder) {
    std::vector<std::uint8_t> out;
    std::uint8_t value = 0U;
    while (decoder.pop_byte(&value)) {
        out.push_back(value);
    }
    return out;
}

std::vector<prf::pr::hdlc::FrameEvent> drain_events(prf::pr::hdlc::HdlcDecoder& decoder) {
    std::vector<prf::pr::hdlc::FrameEvent> out;
    prf::pr::hdlc::FrameEvent event{};
    while (decoder.pop_event(&event)) {
        out.push_back(event);
    }
    return out;
}

std::vector<prf::pr::hdlc::DecodedFrame> drain_frames(prf::pr::hdlc::HdlcDecoder& decoder) {
    std::vector<prf::pr::hdlc::DecodedFrame> out;
    prf::pr::hdlc::DecodedFrame frame{};
    while (decoder.pop_frame(&frame)) {
        out.push_back(frame);
    }
    return out;
}

}  // namespace

TEST_CASE("HDLC decoder performs NRZI decode, destuffing and byte assembly", "[pr][hdlc]") {
    prf::pr::hdlc::HdlcDecoder decoder;
    decoder.reset();

    const std::vector<std::uint8_t> payload = {0x01U, 0x02U, 0xF0U, 0xFFU, 0x7EU};
    const auto levels = build_hdlc_frame_levels(payload);
    for (const bool level : levels) {
        decoder.process_level_bit(level);
    }

    const auto bytes = drain_bytes(decoder);
    const auto events = drain_events(decoder);
    const auto frames = drain_frames(decoder);

    REQUIRE(bytes == payload);
    REQUIRE(events.size() == 2U);
    REQUIRE(events[0] == prf::pr::hdlc::FrameEvent::kFrameStarted);
    REQUIRE(events[1] == prf::pr::hdlc::FrameEvent::kFrameEnded);
    REQUIRE(frames.size() == 1U);
    REQUIRE(frames[0].length == payload.size());
    for (std::size_t i = 0U; i < payload.size(); ++i) {
        REQUIRE(frames[0].bytes[i] == payload[i]);
    }
}

TEST_CASE("HDLC decoder emits abort on invalid run of ones", "[pr][hdlc]") {
    prf::pr::hdlc::HdlcDecoder decoder;
    decoder.reset();

    const std::vector<bool> flag_bits = {false, true, true, true, true, true, true, false};
    const std::vector<bool> invalid_bits = {true, true, true, true, true, true, true, false};
    std::vector<bool> bits;
    bits.insert(bits.end(), flag_bits.begin(), flag_bits.end());
    bits.insert(bits.end(), invalid_bits.begin(), invalid_bits.end());
    const auto levels = nrzi_encode(bits, true);

    for (const bool level : levels) {
        decoder.process_level_bit(level);
    }

    const auto events = drain_events(decoder);
    REQUIRE(events.size() == 2U);
    REQUIRE(events[0] == prf::pr::hdlc::FrameEvent::kFrameStarted);
    REQUIRE(events[1] == prf::pr::hdlc::FrameEvent::kFrameAborted);
}
