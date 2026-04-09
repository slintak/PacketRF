#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "control/auth_policy.hpp"
#include "control/command_descriptor.hpp"
#include "control/limits.hpp"
#include "control/response_writer.hpp"
#include "control/schema.hpp"
#include "config/config_value.hpp"
#include "config/section_schema.hpp"

namespace {

void check_payload(prf::control::ResponseWriter* const writer, const std::vector<uint8_t>& expected) {
    REQUIRE(writer != nullptr);
    const std::span<const uint8_t> payload = writer->payload();
    REQUIRE(payload.size() == expected.size());
    CHECK(std::equal(payload.begin(), payload.end(), expected.begin(), expected.end()));
}

}  // namespace

TEST_CASE("control_schema.encodes_schema_catalog_arrays_first") {
    const std::array<prf::control::CommandDescriptor, 2> commands{{
        {"/a", prf::control::MatchMode::Exact, prf::control::AuthPolicy::PublicRead, nullptr, nullptr},
        {"/b", prf::control::MatchMode::Prefix, prf::control::AuthPolicy::AdminOnly, nullptr, nullptr},
    }};

    std::array<uint8_t, prf::control::kControlMaxWireBytes> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};
    REQUIRE(prf::control::schema::append_schema_catalog(
        &writer,
        "/schema",
        std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size())
    ));

    // {
    //   0:0,1:0,2:"/schema",
    //   10:[ {0:"/a",1:0,2:0}, {0:"/b",1:2,2:1} ]
    // }
    const std::vector<uint8_t> expected{
        0xA4u, 0x00u, 0x00u, 0x01u, 0x00u, 0x02u, 0x67u, 0x2Fu, 0x73u, 0x63u, 0x68u, 0x65u, 0x6Du, 0x61u, 0x0Au,
        0x82u, 0xA3u, 0x00u, 0x62u, 0x2Fu, 0x61u, 0x01u, 0x00u, 0x02u, 0x00u, 0xA3u, 0x00u, 0x62u, 0x2Fu, 0x62u,
        0x01u, 0x02u, 0x02u, 0x01u,
    };
    check_payload(&writer, expected);
}

TEST_CASE("control_schema.encodes_schema_target_arrays_first") {
    const std::array<const char*, 2> targets{"status", "set"};
    const std::array<prf::config::SectionKeySpec, 1> specs{
        prf::config::SectionKeySpec{"enabled", prf::config::ConfigValue(true), nullptr},
    };

    std::array<uint8_t, prf::control::kControlMaxWireBytes> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};
    REQUIRE(prf::control::schema::append_schema_target(
        &writer,
        "/x",
        std::span<const char* const>(targets.data(), targets.size()),
        std::span<const prf::config::SectionKeySpec>(specs.data(), specs.size())
    ));

    // {0:0,1:1,2:"/x",20:["status","set"],21:[{0:"enabled",1:0,2:2}]}
    const std::vector<uint8_t> expected{
        0xA5u, 0x00u, 0x00u, 0x01u, 0x01u, 0x02u, 0x62u, 0x2Fu, 0x78u, 0x14u, 0x82u, 0x66u, 0x73u, 0x74u, 0x61u,
        0x74u, 0x75u, 0x73u, 0x63u, 0x73u, 0x65u, 0x74u, 0x15u, 0x81u, 0xA3u, 0x00u, 0x67u, 0x65u, 0x6Eu, 0x61u,
        0x62u, 0x6Cu, 0x65u, 0x64u, 0x01u, 0x00u, 0x02u, 0x02u,
    };
    check_payload(&writer, expected);
}

TEST_CASE("control_schema.rejects_null_outputs") {
    const std::array<prf::control::CommandDescriptor, 1> commands{{
        {"/a", prf::control::MatchMode::Exact, prf::control::AuthPolicy::PublicRead, nullptr, nullptr},
    }};
    const std::array<const char*, 1> targets{"status"};
    const std::array<prf::config::SectionKeySpec, 1> specs{
        prf::config::SectionKeySpec{"enabled", prf::config::ConfigValue(true), nullptr},
    };

    CHECK_FALSE(prf::control::schema::append_schema_catalog(
        nullptr,
        "/schema",
        std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size())
    ));
    CHECK_FALSE(prf::control::schema::append_schema_target(
        nullptr,
        "/x",
        std::span<const char* const>(targets.data(), targets.size()),
        std::span<const prf::config::SectionKeySpec>(specs.data(), specs.size())
    ));
}

TEST_CASE("control_schema.rejects_descriptor_count_over_hard_cap") {
    std::array<prf::control::CommandDescriptor, 65> commands{};
    for (size_t i = 0; i < commands.size(); ++i) {
        commands[i] = prf::control::CommandDescriptor{
            "/x",
            prf::control::MatchMode::Exact,
            prf::control::AuthPolicy::PublicRead,
            nullptr,
            nullptr,
        };
    }

    std::array<uint8_t, prf::control::kControlMaxWireBytes> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};
    CHECK_FALSE(prf::control::schema::append_schema_catalog(
        &writer,
        "/schema",
        std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size())
    ));
}

TEST_CASE("control_schema.rejects_field_count_over_hard_cap") {
    std::array<prf::control::schema::FieldSpec, 65> fields{};
    for (size_t i = 0; i < fields.size(); ++i) {
        fields[i] = prf::control::schema::FieldSpec{
            "enabled",
            prf::control::protocol::wire::WireType::Bool,
            prf::control::protocol::wire::AccessMode::ReadOnly,
        };
    }

    std::array<uint8_t, prf::control::kControlMaxWireBytes> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};
    CHECK_FALSE(prf::control::schema::append_schema_target(
        &writer,
        "/x",
        std::span<const char* const>{},
        std::span<const prf::control::schema::FieldSpec>(fields.data(), fields.size())
    ));
}
