#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "control/protocol/wire_format.hpp"
#include "control/response_writer.hpp"

namespace {

void check_payload(prf::control::ResponseWriter* const writer, const std::vector<uint8_t>& expected) {
    REQUIRE(writer != nullptr);
    const std::span<const uint8_t> payload = writer->payload();
    REQUIRE(payload.size() == expected.size());
    CHECK(std::equal(payload.begin(), payload.end(), expected.begin(), expected.end()));
}

}  // namespace

TEST_CASE("response_writer_wire.encodes_ok_envelope_with_integer_keys") {
    std::array<uint8_t, 128> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};

    REQUIRE(writer.wire_begin_ok_response(prf::control::protocol::wire::Kind::SchemaCatalog, "/schema", 0u));

    // {0:0,1:0,2:"/schema"}
    const std::vector<uint8_t> expected{
        0xA3u, 0x00u, 0x00u, 0x01u, 0x00u, 0x02u, 0x67u, 0x2Fu, 0x73u, 0x63u, 0x68u, 0x65u, 0x6Du, 0x61u,
    };
    check_payload(&writer, expected);
}

TEST_CASE("response_writer_wire.encodes_error_envelope_with_detail") {
    std::array<uint8_t, 128> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};

    REQUIRE(writer.wire_begin_error_response("/x", 1000u, "bad"));

    // {0:1,2:"/x",3:1000,4:"bad"}
    const std::vector<uint8_t> expected{
        0xA4u, 0x00u, 0x01u, 0x02u, 0x62u, 0x2Fu, 0x78u, 0x03u, 0x19u, 0x03u, 0xE8u, 0x04u, 0x63u, 0x62u, 0x61u, 0x64u,
    };
    check_payload(&writer, expected);
}

TEST_CASE("response_writer_wire.encodes_nested_array_of_maps_payload") {
    std::array<uint8_t, 128> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};

    REQUIRE(writer.wire_start_map(1u));
    REQUIRE(writer.wire_add_key_u64(40u));
    REQUIRE(writer.wire_begin_array(1u));
    REQUIRE(writer.wire_begin_map(1u));
    REQUIRE(writer.wire_add_key_text("id"));
    REQUIRE(writer.wire_add_text("us0"));

    // {40:[{"id":"us0"}]}
    const std::vector<uint8_t> expected{
        0xA1u, 0x18u, 0x28u, 0x81u, 0xA1u, 0x62u, 0x69u, 0x64u, 0x63u, 0x75u, 0x73u, 0x30u,
    };
    check_payload(&writer, expected);
}

TEST_CASE("response_writer_wire.rejects_key_longer_than_limit") {
    std::array<uint8_t, 128> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};

    REQUIRE(writer.wire_start_map(1u));
    const std::string long_key(65u, 'k');
    CHECK_FALSE(writer.wire_add_key_text(long_key));
    CHECK(writer.overflowed());
}

TEST_CASE("response_writer_wire.rejects_path_longer_than_limit") {
    std::array<uint8_t, 128> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};

    const std::string long_path(97u, 'p');
    CHECK_FALSE(writer.wire_begin_ok_response(prf::control::protocol::wire::Kind::Data, long_path, 0u));
    CHECK(writer.overflowed());
}

TEST_CASE("response_writer_wire.rejects_array_count_over_hard_cap") {
    std::array<uint8_t, 64> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};

    REQUIRE(writer.wire_start_map(1u));
    REQUIRE(writer.wire_add_key_u64(40u));
    CHECK_FALSE(writer.wire_begin_array(65u));
    CHECK(writer.overflowed());
}

TEST_CASE("response_writer_wire.clamps_payload_budget_to_1400_bytes") {
    std::array<uint8_t, 1600> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};

    REQUIRE(writer.wire_start_map(1u));
    REQUIRE(writer.wire_add_key_u64(30u));
    REQUIRE(writer.wire_begin_map(1u));
    REQUIRE(writer.wire_add_key_text("blob"));
    const std::array<uint8_t, 1390> data{};
    CHECK_FALSE(writer.wire_add_bytes(data));
    CHECK(writer.overflowed());
}
