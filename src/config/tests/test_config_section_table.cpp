#include <filesystem>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "config/unix_file_backend.hpp"
#include "test_support.hpp"
#include "tinycbor_test_utils.hpp"

namespace {

using prf::config::ConfigStore;
using prf::config::ConfigValueType;
using prf::config::UnixFileConfigBackend;
using prf::config::test_support::make_temp_dir;
namespace fixture = prf::config::test_support::typed_section_fixture;

}  // namespace

TEST_CASE("config_schema_invalid_stored_value_falls_back_to_default_and_rewrites_on_commit") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);

    prf::test::TestTextMap seeded{};
    seeded.emplace_back("modulation_id", prf::test::TestCborValue(static_cast<uint64_t>(99u)));
    std::vector<uint8_t> seeded_bytes{};
    REQUIRE(prf::test::encode_text_keyed_map(seeded, &seeded_bytes));
    REQUIRE(backend->write_file_atomic("npr1.cbor", seeded_bytes));

    ConfigStore store(backend);
    fixture::TestConfigSection section(store.open_section(fixture::make_test_section_schema("npr1")));
    REQUIRE(section.valid());

    uint64_t modulation = 0u;
    REQUIRE(section.get<fixture::ModulationId>(&modulation));
    CHECK(modulation == fixture::ModulationId::default_value());

    REQUIRE(section.commit());

    std::vector<uint8_t> committed{};
    CHECK(backend->read_file("npr1.cbor", &committed) == prf::config::ConfigReadStatus::NotFound);

    std::filesystem::remove_all(root);
}

TEST_CASE("config_schema_contains_expected_defaults_and_types") {
    const auto schema = fixture::make_test_section_schema("npr1");
    const auto* callsign = schema.find_key(fixture::Callsign::name());
    const auto* modulation = schema.find_key(fixture::ModulationId::name());
    const auto* pool_size = schema.find_key(fixture::RequestedIpPoolSize::name());
    const auto* network_id = schema.find_key(fixture::NetworkId::name());

    REQUIRE(callsign != nullptr);
    REQUIRE(modulation != nullptr);
    REQUIRE(pool_size != nullptr);
    REQUIRE(network_id != nullptr);

    CHECK(callsign->default_value.type() == ConfigValueType::String);
    CHECK(modulation->default_value.type() == ConfigValueType::UInt64);
    CHECK(pool_size->default_value.type() == ConfigValueType::UInt64);
    CHECK(network_id->default_value.type() == ConfigValueType::UInt64);

    uint64_t default_pool = 0u;
    REQUIRE(pool_size->default_value.as_uint64(&default_pool));
    CHECK(default_pool >= fixture::kMinRequestedIpPoolSize);
}

TEST_CASE("config_typed_section_key_table_set_get_commit_roundtrip") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);
    ConfigStore store(backend);

    fixture::TestConfigSection section(store.open_section(fixture::make_test_section_schema("npr1")));
    REQUIRE(section.valid());

    REQUIRE(section.set<fixture::Callsign>("OK5VAS-RP"));
    REQUIRE(section.set<fixture::ModulationId>(24u));
    REQUIRE(section.set<fixture::TxPowerRaw>(0xFFu));
    REQUIRE(section.set<fixture::RequestedIpPoolSize>(1u));
    REQUIRE(section.commit());

    std::string callsign{};
    uint64_t modulation = 0u;
    uint64_t tx_power_raw = 0u;
    uint64_t requested_pool = 0u;
    REQUIRE(section.get<fixture::Callsign>(&callsign));
    REQUIRE(section.get<fixture::ModulationId>(&modulation));
    REQUIRE(section.get<fixture::TxPowerRaw>(&tx_power_raw));
    REQUIRE(section.get<fixture::RequestedIpPoolSize>(&requested_pool));

    CHECK(callsign == "OK5VAS-RP");
    CHECK(modulation == 24u);
    CHECK(tx_power_raw == 0x7Fu);
    CHECK(requested_pool == fixture::kMinRequestedIpPoolSize);
    CHECK(section.get<fixture::NetworkId>() == 0u);

    std::filesystem::remove_all(root);
}
