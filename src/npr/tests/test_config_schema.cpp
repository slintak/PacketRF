#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "npr/config.hpp"

namespace {

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("npr_config_schema_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

}  // namespace

TEST_CASE("npr_config_schema.role_accepts_only_supported_values") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    REQUIRE(config.valid());

    REQUIRE(config.set<npr::cfg::Role>("slave"));
    CHECK(npr::cfg::effective_role(config) == npr::cfg::NprRole::Slave);
    REQUIRE(config.set<npr::cfg::Role>("master"));
    CHECK(npr::cfg::effective_role(config) == npr::cfg::NprRole::Master);
    CHECK_FALSE(config.set<npr::cfg::Role>("relay"));

    std::filesystem::remove_all(root);
}

TEST_CASE("npr_config_schema.radio_enabled_defaults_to_false") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    REQUIRE(config.valid());
    CHECK_FALSE(config.get<npr::cfg::RadioEnabled>());

    std::filesystem::remove_all(root);
}

TEST_CASE("npr_config_schema.slave_requested_ip_size_uses_single_numeric_key") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    REQUIRE(config.valid());
    const uint64_t expected_default = std::max<uint64_t>(
        npr::cfg::kMinRequestedIpPoolSize,
        static_cast<uint64_t>(NPR_RADIO_REQUESTED_IP_SIZE)
    );
    CHECK(npr::cfg::default_requested_ip_pool_size() == expected_default);
    CHECK(npr::cfg::effective_slave_ip_pool(config) == expected_default);

    REQUIRE(config.set<npr::cfg::SlaveRequestedIpSize>(9u));
    CHECK(npr::cfg::effective_slave_ip_pool(config) == 9u);
    std::filesystem::remove_all(root);
}

TEST_CASE("npr_config_schema.requested_pool_size_is_clamped_to_minimum_two") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    REQUIRE(config.valid());

    REQUIRE(config.set<npr::cfg::SlaveRequestedIpSize>(1u));
    CHECK(config.get<npr::cfg::SlaveRequestedIpSize>() == 2u);

    std::filesystem::remove_all(root);
}

TEST_CASE("npr_config_schema.master_pool_must_be_non_empty") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    REQUIRE(config.valid());

    CHECK(config.get<npr::cfg::MasterPool>() == "pool3");
    REQUIRE(config.set<npr::cfg::MasterPool>("pool2"));
    CHECK(config.get<npr::cfg::MasterPool>() == "pool2");
    CHECK_FALSE(config.set<npr::cfg::MasterPool>(""));
    REQUIRE(config.set<npr::cfg::MasterPool>("lan_pool"));
    CHECK(config.get<npr::cfg::MasterPool>() == "lan_pool");

    std::filesystem::remove_all(root);
}
