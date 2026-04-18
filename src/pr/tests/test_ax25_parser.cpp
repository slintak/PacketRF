#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "pr/ax25/parser.hpp"
#include "pr/tests/ax25_test_utils.hpp"

namespace {

using prf::pr::tests::ax25_utils::AddressSpec;
using prf::pr::tests::ax25_utils::build_ui_frame_no_fcs;

}  // namespace

TEST_CASE("AX25 parser decodes callsigns, SSID and repeater list", "[pr][ax25][parser]") {
    const AddressSpec dst{"APRS", 0U, false};
    const AddressSpec src{"N0CALL", 9U, false};
    const std::vector<AddressSpec> reps = {
        {"WIDE1", 1U, false},
        {"WIDE2", 2U, true},
    };
    const std::vector<std::uint8_t> info = {0x45U, 0x00U, 0x01U, 0x02U};
    const auto frame = build_ui_frame_no_fcs(dst, src, reps, 0xCCU, info);

    prf::pr::ax25::ParsedUiFrame parsed{};
    prf::pr::ax25::ParseError err = prf::pr::ax25::ParseError::kNone;
    REQUIRE(prf::pr::ax25::parse_ui_frame(frame, &parsed, &err));
    REQUIRE(err == prf::pr::ax25::ParseError::kNone);
    REQUIRE(parsed.destination.callsign_length == 4U);
    REQUIRE(parsed.destination.callsign[0] == 'A');
    REQUIRE(parsed.destination.callsign[1] == 'P');
    REQUIRE(parsed.destination.callsign[2] == 'R');
    REQUIRE(parsed.destination.callsign[3] == 'S');
    REQUIRE(parsed.source.callsign_length == 6U);
    REQUIRE(parsed.source.ssid == 9U);
    REQUIRE(parsed.repeater_count == 2U);
    REQUIRE(parsed.repeaters[1].ssid == 2U);
    REQUIRE(parsed.repeaters[1].c_or_h);
    REQUIRE(parsed.control == 0x03U);
    REQUIRE(parsed.pid == 0xCCU);
    REQUIRE(parsed.info_length == info.size());
}

TEST_CASE("AX25 parser rejects short and malformed headers", "[pr][ax25][parser]") {
    prf::pr::ax25::ParsedUiFrame parsed{};
    prf::pr::ax25::ParseError err = prf::pr::ax25::ParseError::kNone;

    REQUIRE_FALSE(prf::pr::ax25::parse_ui_frame(std::vector<std::uint8_t>{0x00U, 0x01U}, &parsed, &err));
    REQUIRE(err == prf::pr::ax25::ParseError::kTooShort);

    std::vector<std::uint8_t> malformed(15U, 0U);
    malformed[6] = 0x01U;
    malformed[13] = 0x01U;
    malformed[14] = 0x03U;
    REQUIRE_FALSE(prf::pr::ax25::parse_ui_frame(malformed, &parsed, &err));
    REQUIRE(err == prf::pr::ax25::ParseError::kAddressFieldMalformed);
}

TEST_CASE("AX25 parser validates UI control and PID placement", "[pr][ax25][parser]") {
    const auto valid = build_ui_frame_no_fcs(
        {"QST", 0U, false},
        {"OK1ABC", 3U, false},
        {},
        0xF0U,
        {0x48U, 0x49U});

    prf::pr::ax25::ParsedUiFrame parsed{};
    prf::pr::ax25::ParseError err = prf::pr::ax25::ParseError::kNone;
    REQUIRE(prf::pr::ax25::parse_ui_frame(valid, &parsed, &err));
    REQUIRE(parsed.pid == 0xF0U);
    REQUIRE_FALSE(prf::pr::ax25::pid_is_ipv4(parsed.pid));

    auto non_ui = valid;
    non_ui[14] = 0x13U;
    REQUIRE_FALSE(prf::pr::ax25::parse_ui_frame(non_ui, &parsed, &err));
    REQUIRE(err == prf::pr::ax25::ParseError::kNotUiControl);

    auto missing_pid = valid;
    missing_pid.resize(15U);
    REQUIRE_FALSE(prf::pr::ax25::parse_ui_frame(missing_pid, &parsed, &err));
    REQUIRE(err == prf::pr::ax25::ParseError::kMissingPid);
}
