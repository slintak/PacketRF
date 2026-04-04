#include <array>
#include <chrono>
#include <filesystem>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "net/interface_config.hpp"
#include "net/routing_config.hpp"

namespace {

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("net_interface_config_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

}  // namespace

TEST_CASE("interface_config.ppp_section_defaults_to_management_link_addresses") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::PppConfigSection config(store.open_section(prf::net::cfg::make_ppp_section_schema("ppp1")));
    REQUIRE(config.valid());
    CHECK(config.get<prf::net::cfg::PppEnabled>());
    CHECK(prf::net::cfg::effective_ppp_address_mode(config) == prf::net::cfg::Ipv4ConfigMode::Static);
    CHECK(config.get<prf::net::cfg::PppPool>().empty());
    CHECK(config.get<prf::net::cfg::PppLocalIp>() == 0x0A0A0001u);
    CHECK(config.get<prf::net::cfg::PppPeerIp>() == 0x0A0A0002u);
    CHECK_FALSE(config.get<prf::net::cfg::PppDnsActive>());
    CHECK(config.get<prf::net::cfg::PppDnsServer>() == 0u);

    std::filesystem::remove_all(root);
}

TEST_CASE("interface_config.ppp_section_roundtrips_manual_addressing") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::PppConfigSection config(store.open_section(prf::net::cfg::make_ppp_section_schema("ppp1")));
    REQUIRE(config.valid());
    REQUIRE(config.set<prf::net::cfg::PppEnabled>(true));
    REQUIRE(config.set<prf::net::cfg::PppLocalIp>(0x0A0A0001u));
    REQUIRE(config.set<prf::net::cfg::PppPeerIp>(0x0A0A0002u));
    REQUIRE(config.set<prf::net::cfg::PppDnsActive>(true));
    REQUIRE(config.set<prf::net::cfg::PppDnsServer>(0x08080808u));
    REQUIRE(config.commit());

    CHECK(config.get<prf::net::cfg::PppEnabled>());
    CHECK(config.get<prf::net::cfg::PppLocalIp>() == 0x0A0A0001u);
    CHECK(config.get<prf::net::cfg::PppPeerIp>() == 0x0A0A0002u);
    CHECK(config.get<prf::net::cfg::PppDnsActive>());
    CHECK(config.get<prf::net::cfg::PppDnsServer>() == 0x08080808u);

    std::filesystem::remove_all(root);
}

TEST_CASE("interface_config.eth_section_mode_accepts_disabled_static_and_dhcp") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::EthConfigSection config(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(config.valid());

    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::Dhcp);
    REQUIRE(config.set<prf::net::cfg::EthMode>("static"));
    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::Static);
    REQUIRE(config.set<prf::net::cfg::EthMode>("dhcp"));
    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::Dhcp);
    REQUIRE(config.set<prf::net::cfg::EthMode>("disabled"));
    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::Disabled);
    CHECK_FALSE(config.set<prf::net::cfg::EthMode>("pppoe"));

    std::filesystem::remove_all(root);
}

TEST_CASE("interface_config.eth_section_keeps_static_ipv4_fields") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::EthConfigSection config(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(config.valid());
    REQUIRE(config.set<prf::net::cfg::EthMode>("static"));
    REQUIRE(config.set<prf::net::cfg::EthIp>(0xC0A80002u));
    REQUIRE(config.set<prf::net::cfg::EthSubnetMask>(0xFFFFFF00u));
    REQUIRE(config.set<prf::net::cfg::EthGateway>(0xC0A80001u));
    REQUIRE(config.set<prf::net::cfg::EthDnsActive>(true));
    REQUIRE(config.set<prf::net::cfg::EthDnsServer>(0x08080808u));
    REQUIRE(config.commit());

    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::Static);
    CHECK(config.get<prf::net::cfg::EthIp>() == 0xC0A80002u);
    CHECK(config.get<prf::net::cfg::EthSubnetMask>() == 0xFFFFFF00u);
    CHECK(config.get<prf::net::cfg::EthGateway>() == 0xC0A80001u);
    CHECK(config.get<prf::net::cfg::EthDnsActive>());
    CHECK(config.get<prf::net::cfg::EthDnsServer>() == 0x08080808u);

    std::filesystem::remove_all(root);
}

TEST_CASE("interface_config.eth_section_supports_pool_and_optional_mac") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::EthConfigSection config(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(config.valid());
    CHECK(config.get<prf::net::cfg::EthPool>() == "pool1");
    CHECK(config.get<prf::net::cfg::EthMac>().empty());

    REQUIRE(config.set<prf::net::cfg::EthMode>("dhcp"));
    REQUIRE(config.set<prf::net::cfg::EthPool>("pool2"));
    REQUIRE(config.set<prf::net::cfg::EthMac>("02:11:22:33:44:55"));
    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::Dhcp);
    CHECK(config.get<prf::net::cfg::EthPool>() == "pool2");
    CHECK(config.get<prf::net::cfg::EthMac>() == "02:11:22:33:44:55");
    CHECK_FALSE(config.set<prf::net::cfg::EthMac>("03:11:22:33:44:55"));
    CHECK_FALSE(config.set<prf::net::cfg::EthMac>("invalid"));
    CHECK(config.get<prf::net::cfg::EthParpMode>() == "proxy");
    CHECK(config.get<prf::net::cfg::EthParpPool>() == "pool1");
    CHECK(config.get<prf::net::cfg::EthParpMatch>() == "out-of-range");
    CHECK(config.get<prf::net::cfg::EthParpTargetInterface>() == "np2");
    REQUIRE(config.set<prf::net::cfg::EthParpMode>("proxy"));
    REQUIRE(config.set<prf::net::cfg::EthParpMatch>("out-of-range"));
    REQUIRE(config.set<prf::net::cfg::EthParpPool>("pool3"));
    REQUIRE(config.set<prf::net::cfg::EthParpTargetInterface>("ppp1"));
    CHECK_FALSE(config.set<prf::net::cfg::EthParpMode>("on"));
    CHECK_FALSE(config.set<prf::net::cfg::EthParpMatch>("outside"));
    CHECK_FALSE(config.set<prf::net::cfg::EthParpTargetInterface>("bad.iface"));

    std::filesystem::remove_all(root);
}

TEST_CASE("interface_config.parse_mac_address_parses_colon_hex") {
    std::array<uint8_t, 6> mac{};
    REQUIRE(prf::net::cfg::parse_mac_address("02:ab:CD:00:10:ff", &mac));
    CHECK(mac[0] == 0x02u);
    CHECK(mac[1] == 0xABu);
    CHECK(mac[2] == 0xCDu);
    CHECK(mac[3] == 0x00u);
    CHECK(mac[4] == 0x10u);
    CHECK(mac[5] == 0xFFu);
    CHECK_FALSE(prf::net::cfg::parse_mac_address("03:ab:cd:00:10:ff", &mac));
    CHECK_FALSE(prf::net::cfg::parse_mac_address("02-ab-cd-00-10-ff", &mac));
}

TEST_CASE("interface_config.usb_section_defaults_to_dhcp_service_addressing") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::UsbConfigSection config(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    REQUIRE(config.valid());

    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::FromPool);
    CHECK(config.get<prf::net::cfg::UsbPool>() == "pool2");
    CHECK(config.get<prf::net::cfg::UsbIp>() == 0x0A0A0002u);
    CHECK(config.get<prf::net::cfg::UsbSubnetMask>() == 0xFFFFFF00u);
    CHECK(config.get<prf::net::cfg::UsbGateway>() == 0x0A0A0001u);
    CHECK(config.get<prf::net::cfg::UsbDnsActive>());
    CHECK(config.get<prf::net::cfg::UsbDnsServer>() == 0x0A0A0001u);

    std::filesystem::remove_all(root);
}

TEST_CASE("interface_config.usb_section_accepts_static_dhcp_and_from_pool_modes") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::UsbConfigSection config(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    REQUIRE(config.valid());

    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::FromPool);
    REQUIRE(config.set<prf::net::cfg::UsbMode>("static"));
    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::Static);
    REQUIRE(config.set<prf::net::cfg::UsbMode>("dhcp"));
    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::Dhcp);
    REQUIRE(config.set<prf::net::cfg::UsbMode>("from-pool"));
    REQUIRE(config.set<prf::net::cfg::UsbPool>("pool1"));
    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::FromPool);
    CHECK(config.get<prf::net::cfg::UsbPool>() == "pool1");
    REQUIRE(config.set<prf::net::cfg::UsbMode>("disabled"));
    CHECK(prf::net::cfg::effective_ipv4_mode(config) == prf::net::cfg::Ipv4ConfigMode::Disabled);
    CHECK_FALSE(config.set<prf::net::cfg::UsbMode>("pppoe"));
    CHECK(config.get<prf::net::cfg::UsbParpMode>() == "standard");
    CHECK(config.get<prf::net::cfg::UsbParpPool>() == "pool1");
    CHECK(config.get<prf::net::cfg::UsbParpMatch>() == "in-range");
    CHECK(config.get<prf::net::cfg::UsbParpTargetInterface>() == "np2");
    REQUIRE(config.set<prf::net::cfg::UsbParpMode>("proxy"));
    REQUIRE(config.set<prf::net::cfg::UsbParpMatch>("out-of-range"));
    REQUIRE(config.set<prf::net::cfg::UsbParpPool>("pool4"));
    REQUIRE(config.set<prf::net::cfg::UsbParpTargetInterface>("et1"));
    CHECK_FALSE(config.set<prf::net::cfg::UsbParpMode>("enabled"));
    CHECK_FALSE(config.set<prf::net::cfg::UsbParpTargetInterface>("bad.iface"));

    std::filesystem::remove_all(root);
}

TEST_CASE("interface_config.ppp_section_accepts_from_pool_address_mode") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::PppConfigSection config(store.open_section(prf::net::cfg::make_ppp_section_schema("ppp1")));
    REQUIRE(config.valid());
    REQUIRE(config.set<prf::net::cfg::PppAddressMode>("from-pool"));
    REQUIRE(config.set<prf::net::cfg::PppPool>("pool1"));
    CHECK(prf::net::cfg::effective_ppp_address_mode(config) == prf::net::cfg::Ipv4ConfigMode::FromPool);
    CHECK(config.get<prf::net::cfg::PppPool>() == "pool1");
    CHECK_FALSE(config.set<prf::net::cfg::PppAddressMode>("dhcp"));

    std::filesystem::remove_all(root);
}

TEST_CASE("interface_config.routing_section_defaults_to_auto") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::RoutingConfigSection config(store.open_section(prf::net::cfg::make_routing_section_schema("routing1")));
    REQUIRE(config.valid());
    const auto policy = prf::net::cfg::effective_default_route_policy(config);
    CHECK_FALSE(policy.none);
    CHECK(policy.auto_select);
    CHECK(policy.interface_name.empty());

    std::filesystem::remove_all(root);
}

TEST_CASE("interface_config.routing_section_accepts_first_milestone_targets") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::RoutingConfigSection config(store.open_section(prf::net::cfg::make_routing_section_schema("routing1")));
    REQUIRE(config.valid());

    REQUIRE(config.set<prf::net::cfg::DefaultInterfaceKey>("none"));
    auto policy = prf::net::cfg::effective_default_route_policy(config);
    CHECK(policy.none);
    CHECK_FALSE(policy.auto_select);
    CHECK(policy.interface_name.empty());
    REQUIRE(config.set<prf::net::cfg::DefaultInterfaceKey>("np2"));
    policy = prf::net::cfg::effective_default_route_policy(config);
    CHECK_FALSE(policy.none);
    CHECK_FALSE(policy.auto_select);
    CHECK(policy.interface_name == "np2");
    REQUIRE(config.set<prf::net::cfg::DefaultInterfaceKey>("et1"));
    policy = prf::net::cfg::effective_default_route_policy(config);
    CHECK(policy.interface_name == "et1");
    REQUIRE(config.set<prf::net::cfg::DefaultInterfaceKey>("us0"));
    policy = prf::net::cfg::effective_default_route_policy(config);
    CHECK(policy.interface_name == "us0");
    REQUIRE(config.set<prf::net::cfg::DefaultInterfaceKey>("ppp1"));
    policy = prf::net::cfg::effective_default_route_policy(config);
    CHECK(policy.interface_name == "ppp1");
    REQUIRE(config.set<prf::net::cfg::DefaultInterfaceKey>("eth-backup_2"));
    policy = prf::net::cfg::effective_default_route_policy(config);
    CHECK(policy.interface_name == "eth-backup_2");
    REQUIRE(config.set<prf::net::cfg::DefaultInterfaceKey>("auto"));
    policy = prf::net::cfg::effective_default_route_policy(config);
    CHECK_FALSE(policy.none);
    CHECK(policy.auto_select);
    CHECK(policy.interface_name.empty());
    CHECK_FALSE(config.set<prf::net::cfg::DefaultInterfaceKey>("bad.iface"));

    std::filesystem::remove_all(root);
}
