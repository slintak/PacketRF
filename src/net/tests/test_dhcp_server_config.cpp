#include <chrono>
#include <filesystem>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "net/dhcps/dhcp_server_config.hpp"

namespace {

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const auto dir = std::filesystem::temp_directory_path() / ("dhcps_cfg_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

}  // namespace

TEST_CASE("dhcp_server_config.defaults_match_spec") {
    const auto root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::dhcps::cfg::DhcpServerConfigSection dhcps1(store.open_section(prf::net::dhcps::cfg::make_dhcp_server_section_schema("dhcps1")));
    REQUIRE(dhcps1.valid());
    CHECK(dhcps1.get<prf::net::dhcps::cfg::DhcpEnabled>());
    CHECK(dhcps1.get<prf::net::dhcps::cfg::DhcpInterface>() == "us0");
    CHECK(dhcps1.get<prf::net::dhcps::cfg::DhcpPool>() == "pool2");
    prf::net::dhcps::cfg::DhcpServerConfigSection dhcps2(store.open_section(prf::net::dhcps::cfg::make_dhcp_server_section_schema("dhcps2")));
    REQUIRE(dhcps2.valid());
    CHECK(dhcps2.get<prf::net::dhcps::cfg::DhcpEnabled>());
    CHECK(dhcps2.get<prf::net::dhcps::cfg::DhcpInterface>() == "et1");
    CHECK(dhcps2.get<prf::net::dhcps::cfg::DhcpPool>() == "pool1");

    std::filesystem::remove_all(root);
}

TEST_CASE("dhcp_server_config.disabled_is_valid") {
    const auto root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::dhcps::cfg::DhcpServerConfigSection section(store.open_section(prf::net::dhcps::cfg::make_dhcp_server_section_schema("dhcps3")));
    REQUIRE(section.valid());
    CHECK(prf::net::dhcps::cfg::dhcp_server_config_is_valid(section));

    std::filesystem::remove_all(root);
}

TEST_CASE("dhcp_server_config.enabled_requires_interface_and_pool") {
    const auto root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::dhcps::cfg::DhcpServerConfigSection section(store.open_section(prf::net::dhcps::cfg::make_dhcp_server_section_schema("dhcps3")));
    REQUIRE(section.valid());
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpEnabled>(true));
    CHECK_FALSE(prf::net::dhcps::cfg::dhcp_server_config_is_valid(section));
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpInterface>("us0"));
    CHECK_FALSE(prf::net::dhcps::cfg::dhcp_server_config_is_valid(section));
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpPool>("pool1"));
    CHECK(prf::net::dhcps::cfg::dhcp_server_config_is_valid(section));

    std::filesystem::remove_all(root);
}

TEST_CASE("dhcp_server_config.validates_bounds_and_ntp") {
    const auto root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::dhcps::cfg::DhcpServerConfigSection section(store.open_section(prf::net::dhcps::cfg::make_dhcp_server_section_schema("dhcps3")));
    REQUIRE(section.valid());
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpEnabled>(true));
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpInterface>("us0"));
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpPool>("pool1"));
    CHECK_FALSE(section.set<prf::net::dhcps::cfg::DhcpLeaseTimeS>(59u));
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpLeaseTimeS>(60u));
    CHECK_FALSE(section.set<prf::net::dhcps::cfg::DhcpOfferTimeoutS>(0u));
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpOfferTimeoutS>(15u));
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpMtuActive>(true));
    CHECK_FALSE(section.set<prf::net::dhcps::cfg::DhcpMtu>(575u));
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpMtu>(1500u));
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpNtpServer1Active>(true));
    CHECK_FALSE(prf::net::dhcps::cfg::dhcp_server_config_is_valid(section));
    REQUIRE(section.set<prf::net::dhcps::cfg::DhcpNtpServer1>(0x01020304u));
    CHECK(prf::net::dhcps::cfg::dhcp_server_config_is_valid(section));

    std::filesystem::remove_all(root);
}
