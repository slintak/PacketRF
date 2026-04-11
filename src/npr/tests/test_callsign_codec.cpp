#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "npr/callsign_codec.hpp"

namespace {

bool mock_reader_ok(uint8_t out_device_id_8[8]) {
    if (out_device_id_8 == nullptr) {
        return false;
    }
    constexpr uint8_t kMockId[8] = {0x10u, 0x20u, 0x30u, 0x40u, 0x50u, 0x60u, 0xA1u, 0xB2u};
    std::memcpy(out_device_id_8, kMockId, sizeof(kMockId));
    return true;
}

bool mock_reader_zero_tail(uint8_t out_device_id_8[8]) {
    if (out_device_id_8 == nullptr) {
        return false;
    }
    constexpr uint8_t kMockId[8] = {0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x00u, 0x00u};
    std::memcpy(out_device_id_8, kMockId, sizeof(kMockId));
    return true;
}

bool mock_reader_fail(uint8_t /*out_device_id_8*/[8]) {
    return false;
}

}  // namespace

TEST_CASE("callsign_codec.build_and_extract_roundtrip") {
    using npr::rf::build_callsign_field;
    using npr::rf::callsign_suffix_from_field;

    constexpr uint8_t kPrefix[2] = {0x12u, 0x34u};
    uint8_t field[16]{};
    build_callsign_field(kPrefix, "OK5VAS-RP", field);

    REQUIRE(field[0] == 0x12u);
    REQUIRE(field[1] == 0x34u);

    char suffix[17]{};
    REQUIRE(callsign_suffix_from_field(field, suffix, sizeof(suffix)));
    REQUIRE(std::string_view(suffix) == "OK5VAS-RP");
}

TEST_CASE("callsign_codec.display_replaces_non_printable") {
    using npr::rf::callsign_suffix_to_display;

    constexpr char raw[] = {'A', static_cast<char>(0x01), 'Z', '\0'};
    char display[8]{};
    callsign_suffix_to_display(raw, display, sizeof(display));
    REQUIRE(std::string_view(display) == "A?Z");
}

TEST_CASE("callsign_codec.match_compares_suffix_only") {
    using npr::rf::callsign_suffix_matches_field;

    std::array<uint8_t, 16u> field{};
    field[0] = 0xAAu;
    field[1] = 0xBBu;
    field[2] = 'O';
    field[3] = 'K';
    field[4] = '5';

    REQUIRE(callsign_suffix_matches_field("OK5", field.data()));
    REQUIRE_FALSE(callsign_suffix_matches_field("OK6", field.data()));
}

TEST_CASE("callsign_codec.identity_match_checks_prefix_and_suffix") {
    constexpr uint8_t kPrefix[2] = {0xA1u, 0xB2u};
    uint8_t field[16]{};
    npr::rf::build_callsign_field(kPrefix, "OK5VAS-RP", field);

    REQUIRE(npr::rf::callsign_identity_matches_field(kPrefix, "OK5VAS-RP", field));

    constexpr uint8_t kOtherPrefix[2] = {0xA1u, 0xB3u};
    REQUIRE_FALSE(npr::rf::callsign_identity_matches_field(kOtherPrefix, "OK5VAS-RP", field));
    REQUIRE_FALSE(npr::rf::callsign_identity_matches_field(kPrefix, "OK5VAS-RX", field));
}

TEST_CASE("callsign_codec.derive_prefix_from_injected_device_id") {
    uint8_t prefix[2]{};
    REQUIRE(npr::rf::derive_callsign_prefix(prefix, &mock_reader_ok));
    REQUIRE(prefix[0] == 0xA1u);
    REQUIRE(prefix[1] == 0xB2u);
}

TEST_CASE("callsign_codec.derive_prefix_never_returns_zero_bytes") {
    uint8_t prefix[2]{};
    REQUIRE(npr::rf::derive_callsign_prefix(prefix, &mock_reader_zero_tail));
    REQUIRE(prefix[0] != 0u);
    REQUIRE(prefix[1] != 0u);
}

TEST_CASE("callsign_codec.derive_prefix_propagates_reader_failure") {
    uint8_t prefix[2]{0xAAu, 0x55u};
    REQUIRE_FALSE(npr::rf::derive_callsign_prefix(prefix, &mock_reader_fail));
    REQUIRE(prefix[0] == 0xAAu);
    REQUIRE(prefix[1] == 0x55u);
}
