#include <chrono>
#include <filesystem>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "net/pool/pool_config.hpp"

namespace {

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("net_pool_config_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

}  // namespace

TEST_CASE("pool_config.pool_section_accepts_static_and_dynamic_types") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::pool::cfg::PoolConfigSection config(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool1")));
    REQUIRE(config.valid());
    REQUIRE(config.set<prf::net::pool::cfg::PoolTypeKey>("dynamic"));
    REQUIRE(config.set<prf::net::pool::cfg::PoolSourceInterface>("np2"));
    CHECK(prf::net::pool::cfg::pool_config_is_valid(config));
    REQUIRE(config.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(config.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    REQUIRE(config.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(config.set<prf::net::pool::cfg::PoolIpStart>(0xC0A80101u));
    REQUIRE(config.set<prf::net::pool::cfg::PoolIpSize>(16u));
    REQUIRE(config.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));
    CHECK(prf::net::pool::cfg::pool_config_is_valid(config));
    CHECK_FALSE(config.set<prf::net::pool::cfg::PoolTypeKey>("dhcp"));

    std::filesystem::remove_all(root);
}

TEST_CASE("pool_config.pool1_pool2_pool3_expose_factory_defaults") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::pool::cfg::PoolConfigSection pool1(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool1")));
    prf::net::pool::cfg::PoolConfigSection pool2(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool2")));
    prf::net::pool::cfg::PoolConfigSection pool3(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool3")));
    REQUIRE(pool1.valid());
    REQUIRE(pool2.valid());
    REQUIRE(pool3.valid());

    CHECK(pool1.get<prf::net::pool::cfg::PoolEnabled>());
    CHECK(pool1.get<prf::net::pool::cfg::PoolTypeKey>() == "dynamic");
    CHECK(pool1.get<prf::net::pool::cfg::PoolSourceInterface>() == "np2");
    CHECK(prf::net::pool::cfg::pool_config_is_valid(pool1));

    CHECK(pool2.get<prf::net::pool::cfg::PoolEnabled>());
    CHECK(pool2.get<prf::net::pool::cfg::PoolTypeKey>() == "static");
    CHECK(pool2.get<prf::net::pool::cfg::PoolSourceInterface>().empty());
    CHECK(pool2.get<prf::net::pool::cfg::PoolIpStart>() == 0xC0A82A01u);
    CHECK(pool2.get<prf::net::pool::cfg::PoolIpSize>() == 14u);
    CHECK(pool2.get<prf::net::pool::cfg::PoolSubnetMask>() == 0xFFFFFFF0u);
    CHECK(pool2.get<prf::net::pool::cfg::PoolGatewayActive>());
    CHECK(pool2.get<prf::net::pool::cfg::PoolGateway>() == 0xC0A82A01u);
    CHECK_FALSE(pool2.get<prf::net::pool::cfg::PoolDnsActive>());
    CHECK(pool2.get<prf::net::pool::cfg::PoolDnsServer>() == 0u);
    CHECK(prf::net::pool::cfg::pool_config_is_valid(pool2));

    CHECK(pool3.get<prf::net::pool::cfg::PoolEnabled>());
    CHECK(pool3.get<prf::net::pool::cfg::PoolTypeKey>() == "static");
    CHECK(pool3.get<prf::net::pool::cfg::PoolSourceInterface>().empty());
    CHECK(pool3.get<prf::net::pool::cfg::PoolIpStart>() == 0xC0A82B1Fu);
    CHECK(pool3.get<prf::net::pool::cfg::PoolIpSize>() == 225u);
    CHECK(pool3.get<prf::net::pool::cfg::PoolSubnetMask>() == 0xFFFFFF00u);
    CHECK(pool3.get<prf::net::pool::cfg::PoolGatewayActive>());
    CHECK(pool3.get<prf::net::pool::cfg::PoolGateway>() == 0xC0A82B01u);
    CHECK_FALSE(pool3.get<prf::net::pool::cfg::PoolDnsActive>());
    CHECK(pool3.get<prf::net::pool::cfg::PoolDnsServer>() == 0u);
    CHECK(prf::net::pool::cfg::pool_config_is_valid(pool3));

    std::filesystem::remove_all(root);
}

TEST_CASE("pool_config.pool_section_rejects_invalid_static_range_and_source_rules") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::pool::cfg::PoolConfigSection config(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool1")));
    REQUIRE(config.valid());
    REQUIRE(config.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(config.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(config.set<prf::net::pool::cfg::PoolIpStart>(0x0A0A0001u));
    REQUIRE(config.set<prf::net::pool::cfg::PoolIpSize>(60u));
    REQUIRE(config.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFFFFu));
    CHECK_FALSE(prf::net::pool::cfg::pool_config_is_valid(config));

    REQUIRE(config.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));
    REQUIRE(config.set<prf::net::pool::cfg::PoolSourceInterface>("np2"));
    CHECK_FALSE(prf::net::pool::cfg::pool_config_is_valid(config));

    REQUIRE(config.set<prf::net::pool::cfg::PoolTypeKey>("dynamic"));
    CHECK(prf::net::pool::cfg::pool_config_is_valid(config));
    REQUIRE(config.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    CHECK_FALSE(prf::net::pool::cfg::pool_config_is_valid(config));

    std::filesystem::remove_all(root);
}

TEST_CASE("pool_config.max_allocations_validator_enforces_ram_limit") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::pool::cfg::PoolConfigSection config(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool1")));
    REQUIRE(config.valid());
    CHECK_FALSE(config.set<prf::net::pool::cfg::PoolMaxAllocations>(0u));
    CHECK_FALSE(config.set<prf::net::pool::cfg::PoolMaxAllocations>(129u));
    REQUIRE(config.set<prf::net::pool::cfg::PoolMaxAllocations>(128u));

    std::filesystem::remove_all(root);
}
