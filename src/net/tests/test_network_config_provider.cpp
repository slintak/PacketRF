#include <chrono>
#include <filesystem>
#include <array>
#include <string>
#include <span>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "net/interface_config.hpp"
#include "net/network_config_provider.hpp"
#include "net/pool/pool_manager.hpp"
#include "net/routing_config.hpp"
#include "npr/config.hpp"

namespace {

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("npr_network_config_provider_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

class FakePrimaryProvider final : public prf::net::IPrimaryNetifConfigProvider {
public:
    prf::net::Ipv4NetifConfig cfg{};
    bool snapshot_ok = true;

    bool snapshot_primary_ipv4_config(prf::net::Ipv4NetifConfig* const out) override {
        if (out == nullptr) {
            return false;
        }
        *out = cfg;
        return snapshot_ok;
    }
};

prf::net::pool::cfg::PoolConfigSection make_pool(prf::config::ConfigStore& store, const std::string& name) {
    prf::net::pool::cfg::PoolConfigSection section(store.open_section(prf::net::pool::cfg::make_pool_section_schema(name)));
    CHECK(section.valid());
    CHECK(section.set<prf::net::pool::cfg::PoolEnabled>(true));
    CHECK(section.set<prf::net::pool::cfg::PoolTypeKey>("dynamic"));
    CHECK(section.set<prf::net::pool::cfg::PoolSourceInterface>("np2"));
    CHECK(section.set<prf::net::pool::cfg::PoolMaxAllocations>(8u));
    return section;
}

}  // namespace

TEST_CASE("network_config_provider.build_ppp_ipv4_config_uses_management_defaults") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::PppConfigSection ppp_config(store.open_section(prf::net::cfg::make_ppp_section_schema("ppp1")));
    REQUIRE(ppp_config.valid());

    prf::net::PppIpv4Config ppp_cfg{};
    REQUIRE(prf::net::build_ppp_ipv4_config(&ppp_config, nullptr, &ppp_cfg));
    CHECK(ppp_cfg.enabled);
    CHECK(ppp_cfg.local_ip == 0x0A0A0001u);
    CHECK(ppp_cfg.peer_ip == 0x0A0A0002u);
    CHECK_FALSE(ppp_cfg.dns_active);
    CHECK(ppp_cfg.dns_server == 0u);
    CHECK_FALSE(ppp_cfg.set_as_default_route);

    std::filesystem::remove_all(root);
}

TEST_CASE("network_config_provider.build_usb_ipv4_config_uses_static_values_when_selected") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::UsbConfigSection usb_config(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    REQUIRE(usb_config.valid());
    REQUIRE(usb_config.set<prf::net::cfg::UsbMode>("static"));

    prf::net::Ipv4NetifConfig usb_cfg{};
    REQUIRE(prf::net::build_usb_ipv4_config(&usb_config, nullptr, &usb_cfg));
    CHECK(usb_cfg.valid);
    CHECK(usb_cfg.ip_start == 0x0A0A0002u);
    CHECK(usb_cfg.subnet_mask == 0xFFFFFF00u);
    CHECK(usb_cfg.default_route == 0x0A0A0001u);
    CHECK(usb_cfg.default_route_active);
    CHECK(usb_cfg.dns_active);
    CHECK(usb_cfg.dns_value == 0x0A0A0001u);
    CHECK(usb_cfg.modem_ip == 0x0A0A0002u);

    std::filesystem::remove_all(root);
}

TEST_CASE("network_config_provider.build_eth_ipv4_config_uses_pool_in_dhcp_mode") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    auto pool1 = make_pool(store, "pool1");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool1}};
    prf::net::pool::Ipv4PoolManager pool_manager{};
    REQUIRE(pool_manager.init(pools));

    prf::net::pool::PoolSourceSnapshot source{};
    source.valid = true;
    source.ip_start = 0xC0A80040u;
    source.ip_size = 8u;
    source.subnet_mask = 0xFFFFFF00u;
    source.gateway_active = true;
    source.gateway = 0xC0A80001u;
    source.dns_active = true;
    source.dns_server = 0xC0A80001u;
    REQUIRE(pool_manager.publish_source_snapshot("np2", source));

    prf::net::cfg::EthConfigSection eth_config(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(eth_config.valid());
    REQUIRE(eth_config.set<prf::net::cfg::EthMode>("dhcp"));
    REQUIRE(eth_config.set<prf::net::cfg::EthPool>("pool1"));

    prf::net::Ipv4NetifConfig eth_cfg{};
    REQUIRE(prf::net::build_eth_ipv4_config(&eth_config, &pool_manager, &eth_cfg));
    CHECK(eth_cfg.valid);
    CHECK(eth_cfg.ip_start == 0xC0A80040u);
    CHECK(eth_cfg.subnet_mask == 0xFFFFFF00u);
    CHECK(eth_cfg.default_route == 0xC0A80001u);
    CHECK(eth_cfg.default_route_active);
    CHECK(eth_cfg.dns_active);
    CHECK(eth_cfg.dns_value == 0xC0A80001u);

    std::filesystem::remove_all(root);
}

TEST_CASE("network_config_provider.apply_default_route_policy_prefers_route_eligible_eth_like_for_auto") {
    prf::net::cfg::RoutingConfigSection* routing_config = nullptr;

    prf::net::Ipv4NetifConfig netif_cfg{};
    netif_cfg.valid = true;
    prf::net::PppIpv4Config ppp_cfg{};
    ppp_cfg.enabled = true;
    std::array<prf::net::EthernetLikeConfigSnapshot, 2> eth_like_cfgs{};
    eth_like_cfgs[0].iface_name = "us0";
    eth_like_cfgs[0].config.valid = true;
    eth_like_cfgs[0].route_eligible = false;
    eth_like_cfgs[1].iface_name = "et1";
    eth_like_cfgs[1].config.valid = true;
    eth_like_cfgs[1].route_eligible = true;

    prf::net::apply_default_route_policy(
        routing_config,
        &netif_cfg,
        std::span<prf::net::EthernetLikeConfigSnapshot>(eth_like_cfgs.data(), eth_like_cfgs.size()),
        &ppp_cfg
    );
    CHECK_FALSE(netif_cfg.set_as_default_route);
    CHECK_FALSE(eth_like_cfgs[0].config.set_as_default_route);
    CHECK(eth_like_cfgs[1].config.set_as_default_route);
    CHECK_FALSE(ppp_cfg.set_as_default_route);
}

TEST_CASE("network_config_provider.apply_default_route_policy_can_pin_default_to_named_interface") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    prf::net::cfg::RoutingConfigSection routing_config(store.open_section(prf::net::cfg::make_routing_section_schema("routing1")));
    REQUIRE(routing_config.valid());
    REQUIRE(routing_config.set<prf::net::cfg::DefaultInterfaceKey>("uplink0"));

    prf::net::Ipv4NetifConfig netif_cfg{};
    netif_cfg.valid = true;
    prf::net::PppIpv4Config ppp_cfg{};
    ppp_cfg.enabled = true;
    std::array<prf::net::EthernetLikeConfigSnapshot, 2> eth_like_cfgs{};
    eth_like_cfgs[0].iface_name = "us0";
    eth_like_cfgs[0].config.valid = true;
    eth_like_cfgs[1].iface_name = "uplink0";
    eth_like_cfgs[1].config.valid = true;

    prf::net::apply_default_route_policy(
        &routing_config,
        &netif_cfg,
        std::span<prf::net::EthernetLikeConfigSnapshot>(eth_like_cfgs.data(), eth_like_cfgs.size()),
        &ppp_cfg
    );
    CHECK_FALSE(netif_cfg.set_as_default_route);
    CHECK_FALSE(eth_like_cfgs[0].config.set_as_default_route);
    CHECK(eth_like_cfgs[1].config.set_as_default_route);
    CHECK_FALSE(ppp_cfg.set_as_default_route);

    std::filesystem::remove_all(root);
}

TEST_CASE("network_config_provider.apply_default_route_policy_can_pin_default_to_npr_and_ppp") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    prf::net::cfg::RoutingConfigSection routing_config(store.open_section(prf::net::cfg::make_routing_section_schema("routing1")));
    REQUIRE(routing_config.valid());

    prf::net::Ipv4NetifConfig netif_cfg{};
    netif_cfg.valid = true;
    prf::net::PppIpv4Config ppp_cfg{};
    ppp_cfg.enabled = true;
    std::array<prf::net::EthernetLikeConfigSnapshot, 1> eth_like_cfgs{};
    eth_like_cfgs[0].iface_name = "us0";
    eth_like_cfgs[0].config.valid = true;

    REQUIRE(routing_config.set<prf::net::cfg::DefaultInterfaceKey>("np2"));
    prf::net::apply_default_route_policy(
        &routing_config,
        &netif_cfg,
        std::span<prf::net::EthernetLikeConfigSnapshot>(eth_like_cfgs.data(), eth_like_cfgs.size()),
        &ppp_cfg
    );
    CHECK(netif_cfg.set_as_default_route);
    CHECK_FALSE(eth_like_cfgs[0].config.set_as_default_route);
    CHECK_FALSE(ppp_cfg.set_as_default_route);

    netif_cfg.set_as_default_route = false;
    eth_like_cfgs[0].config.set_as_default_route = false;
    ppp_cfg.set_as_default_route = false;
    REQUIRE(routing_config.set<prf::net::cfg::DefaultInterfaceKey>("ppp1"));
    prf::net::apply_default_route_policy(
        &routing_config,
        &netif_cfg,
        std::span<prf::net::EthernetLikeConfigSnapshot>(eth_like_cfgs.data(), eth_like_cfgs.size()),
        &ppp_cfg
    );
    CHECK_FALSE(netif_cfg.set_as_default_route);
    CHECK_FALSE(eth_like_cfgs[0].config.set_as_default_route);
    CHECK(ppp_cfg.set_as_default_route);

    std::filesystem::remove_all(root);
}

TEST_CASE("network_config_provider.apply_default_route_policy_auto_falls_back_to_npr_then_ppp") {
    prf::net::Ipv4NetifConfig netif_cfg{};
    netif_cfg.valid = true;
    prf::net::PppIpv4Config ppp_cfg{};
    ppp_cfg.enabled = true;
    std::array<prf::net::EthernetLikeConfigSnapshot, 1> eth_like_cfgs{};
    eth_like_cfgs[0].iface_name = "us0";
    eth_like_cfgs[0].config.valid = true;
    eth_like_cfgs[0].route_eligible = false;

    prf::net::apply_default_route_policy(
        nullptr,
        &netif_cfg,
        std::span<prf::net::EthernetLikeConfigSnapshot>(eth_like_cfgs.data(), eth_like_cfgs.size()),
        &ppp_cfg
    );
    CHECK(netif_cfg.set_as_default_route);
    CHECK_FALSE(eth_like_cfgs[0].config.set_as_default_route);
    CHECK_FALSE(ppp_cfg.set_as_default_route);

    netif_cfg = prf::net::Ipv4NetifConfig{};
    ppp_cfg = prf::net::PppIpv4Config{};
    ppp_cfg.enabled = true;
    eth_like_cfgs[0].config.set_as_default_route = false;
    prf::net::apply_default_route_policy(
        nullptr,
        &netif_cfg,
        std::span<prf::net::EthernetLikeConfigSnapshot>(eth_like_cfgs.data(), eth_like_cfgs.size()),
        &ppp_cfg
    );
    CHECK_FALSE(netif_cfg.set_as_default_route);
    CHECK_FALSE(eth_like_cfgs[0].config.set_as_default_route);
    CHECK(ppp_cfg.set_as_default_route);
}

TEST_CASE("network_config_provider.combines_primary_usb_and_ppp_views") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::UsbConfigSection usb_config(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    prf::net::cfg::PppConfigSection ppp_config(store.open_section(prf::net::cfg::make_ppp_section_schema("ppp1")));
    prf::net::cfg::RoutingConfigSection routing_config(store.open_section(prf::net::cfg::make_routing_section_schema("routing1")));
    REQUIRE(usb_config.valid());
    REQUIRE(ppp_config.valid());
    REQUIRE(usb_config.set<prf::net::cfg::UsbMode>("static"));
    REQUIRE(routing_config.valid());
    REQUIRE(ppp_config.set<prf::net::cfg::PppEnabled>(true));
    REQUIRE(ppp_config.set<prf::net::cfg::PppLocalIp>(0x0A0A0001u));
    REQUIRE(ppp_config.set<prf::net::cfg::PppPeerIp>(0x0A0A0002u));
    REQUIRE(routing_config.set<prf::net::cfg::DefaultInterfaceKey>("us0"));

    FakePrimaryProvider primary{};
    primary.cfg.valid = true;
    primary.cfg.revision = 1u;
    primary.cfg.ip_start = 0xC0A80002u;
    primary.cfg.subnet_mask = 0xFFFFFF00u;
    primary.cfg.default_route = 0xC0A80001u;
    primary.cfg.default_route_active = true;
    primary.cfg.dns_value = 0x08080808u;
    primary.cfg.dns_active = true;
    primary.cfg.modem_ip = 0xC0A80002u;

    prf::net::CombinedNetworkConfigProvider provider(primary);
    provider.set_usb_config(&usb_config);
    provider.set_ppp_config(&ppp_config);
    provider.set_routing_config(&routing_config);

    prf::net::Ipv4NetifConfig netif_cfg{};
    prf::net::PppIpv4Config ppp_cfg{};
    std::array<prf::net::EthernetLikeConfigSnapshot, 4> eth_like_cfgs{};
    size_t eth_like_count = 0u;
    REQUIRE(provider.snapshot_ipv4_config(
        &netif_cfg,
        std::span<prf::net::EthernetLikeConfigSnapshot>(eth_like_cfgs.data(), eth_like_cfgs.size()),
        &eth_like_count,
        &ppp_cfg
    ));

    prf::net::Ipv4NetifConfig usb_cfg{};
    for (size_t i = 0; i < eth_like_count; ++i) {
        if (eth_like_cfgs[i].iface_name != nullptr && std::string_view(eth_like_cfgs[i].iface_name) == "us0") {
            usb_cfg = eth_like_cfgs[i].config;
            break;
        }
    }

    CHECK(netif_cfg.valid);
    CHECK(netif_cfg.ip_start == 0xC0A80002u);
    CHECK_FALSE(netif_cfg.set_as_default_route);
    CHECK(usb_cfg.valid);
    CHECK(usb_cfg.ip_start == 0x0A0A0002u);
    CHECK(usb_cfg.set_as_default_route);
    CHECK(ppp_cfg.enabled);
    CHECK_FALSE(ppp_cfg.set_as_default_route);

    std::filesystem::remove_all(root);
}

TEST_CASE("network_config_provider.snapshot_exposes_named_ethernet_like_entries") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::UsbConfigSection usb_config(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    prf::net::cfg::EthConfigSection eth_config(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(usb_config.valid());
    REQUIRE(eth_config.valid());
    REQUIRE(usb_config.set<prf::net::cfg::UsbMode>("static"));
    REQUIRE(eth_config.set<prf::net::cfg::EthMode>("static"));
    REQUIRE(eth_config.set<prf::net::cfg::EthIp>(0xC0A80002u));
    REQUIRE(eth_config.set<prf::net::cfg::EthSubnetMask>(0xFFFFFF00u));

    FakePrimaryProvider primary{};
    primary.cfg.valid = true;
    primary.cfg.revision = 5u;
    primary.cfg.ip_start = 0x0A0A0001u;
    primary.cfg.subnet_mask = 0xFFFFFF00u;

    prf::net::CombinedNetworkConfigProvider provider(primary);
    REQUIRE(provider.register_usb_config("us0", &usb_config));
    REQUIRE(provider.register_eth_config("et1", &eth_config));

    prf::net::Ipv4NetifConfig netif_cfg{};
    prf::net::PppIpv4Config ppp_cfg{};
    std::array<prf::net::EthernetLikeConfigSnapshot, 4> eth_like_cfgs{};
    size_t eth_like_count = 0u;
    REQUIRE(provider.snapshot_ipv4_config(
        &netif_cfg,
        std::span<prf::net::EthernetLikeConfigSnapshot>(eth_like_cfgs.data(), eth_like_cfgs.size()),
        &eth_like_count,
        &ppp_cfg
    ));
    REQUIRE(eth_like_count == 2u);
    REQUIRE(eth_like_cfgs[0].iface_name != nullptr);
    REQUIRE(eth_like_cfgs[1].iface_name != nullptr);
    CHECK(std::string_view(eth_like_cfgs[0].iface_name) == "us0");
    CHECK(std::string_view(eth_like_cfgs[1].iface_name) == "et1");
    CHECK(eth_like_cfgs[0].config.valid);
    CHECK(eth_like_cfgs[1].config.valid);

    std::filesystem::remove_all(root);
}

TEST_CASE("network_config_provider.builds_usb_and_ppp_from_pool") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    auto pool1 = make_pool(store, "pool1");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool1}};
    prf::net::pool::Ipv4PoolManager pool_manager;
    REQUIRE(pool_manager.init(pools));

    prf::net::pool::PoolSourceSnapshot source{};
    source.valid = true;
    source.ip_start = 0x0A0A0001u;
    source.ip_size = 8u;
    source.subnet_mask = 0xFFFFFF00u;
    source.gateway_active = true;
    source.gateway = 0x0A0A0001u;
    source.dns_active = true;
    source.dns_server = 0x0A0A0001u;
    source.interface_ip_valid = true;
    source.interface_ip = 0x0A0A0002u;
    REQUIRE(pool_manager.publish_source_snapshot("np2", source));

    prf::net::cfg::UsbConfigSection usb_config(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    prf::net::cfg::PppConfigSection ppp_config(store.open_section(prf::net::cfg::make_ppp_section_schema("ppp1")));
    REQUIRE(usb_config.valid());
    REQUIRE(ppp_config.valid());
    REQUIRE(usb_config.set<prf::net::cfg::UsbMode>("from-pool"));
    REQUIRE(usb_config.set<prf::net::cfg::UsbPool>("pool1"));
    REQUIRE(ppp_config.set<prf::net::cfg::PppAddressMode>("from-pool"));
    REQUIRE(ppp_config.set<prf::net::cfg::PppPool>("pool1"));

    prf::net::Ipv4NetifConfig usb_cfg{};
    prf::net::PppIpv4Config ppp_cfg{};
    REQUIRE(prf::net::build_usb_ipv4_config(&usb_config, &pool_manager, &usb_cfg));
    REQUIRE(prf::net::build_ppp_ipv4_config(&ppp_config, &pool_manager, &ppp_cfg));
    CHECK(usb_cfg.valid);
    CHECK(usb_cfg.ip_start == 0x0A0A0001u);
    CHECK(usb_cfg.revision == 2u);
    CHECK(ppp_cfg.enabled);
    CHECK(ppp_cfg.local_ip == 0x0A0A0003u);
    CHECK(ppp_cfg.peer_ip == 0x0A0A0004u);

    std::filesystem::remove_all(root);
}

TEST_CASE("network_config_provider.builds_usb_service_ip_from_pool_in_dhcp_mode") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    auto pool1 = make_pool(store, "pool1");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool1}};
    prf::net::pool::Ipv4PoolManager pool_manager{};
    REQUIRE(pool_manager.init(pools));

    prf::net::pool::PoolSourceSnapshot source{};
    source.valid = true;
    source.ip_start = 0xC0A80040u;
    source.ip_size = 8u;
    source.subnet_mask = 0xFFFFFF00u;
    source.gateway_active = true;
    source.gateway = 0xC0A80001u;
    source.dns_active = true;
    source.dns_server = 0xC0A80001u;
    REQUIRE(pool_manager.publish_source_snapshot("np2", source));

    prf::net::cfg::UsbConfigSection usb_config(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    REQUIRE(usb_config.valid());
    REQUIRE(usb_config.set<prf::net::cfg::UsbMode>("dhcp"));
    REQUIRE(usb_config.set<prf::net::cfg::UsbPool>("pool1"));

    prf::net::Ipv4NetifConfig usb_cfg{};
    REQUIRE(prf::net::build_usb_ipv4_config(&usb_config, &pool_manager, &usb_cfg));
    CHECK(usb_cfg.valid);
    CHECK(usb_cfg.ip_start == 0xC0A80040u);
    CHECK(usb_cfg.subnet_mask == 0xFFFFFF00u);
    CHECK(usb_cfg.default_route == 0xC0A80001u);
    CHECK(usb_cfg.default_route_active);
    CHECK(usb_cfg.dns_active);
    CHECK(usb_cfg.dns_value == 0xC0A80001u);

    std::filesystem::remove_all(root);
}

TEST_CASE("network_config_provider.uses_section_name_as_pool_client_identity") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    auto pool1 = make_pool(store, "pool1");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool1}};
    prf::net::pool::Ipv4PoolManager pool_manager;
    REQUIRE(pool_manager.init(pools));

    prf::net::pool::PoolSourceSnapshot source{};
    source.valid = true;
    source.ip_start = 0x0A0A0001u;
    source.ip_size = 8u;
    source.subnet_mask = 0xFFFFFF00u;
    source.interface_ip_valid = true;
    source.interface_ip = 0x0A0A0002u;
    REQUIRE(pool_manager.publish_source_snapshot("np2", source));

    prf::net::cfg::UsbConfigSection us0(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    prf::net::cfg::UsbConfigSection usb2(store.open_section(prf::net::cfg::make_usb_section_schema("usb2")));
    REQUIRE(us0.valid());
    REQUIRE(usb2.valid());
    REQUIRE(us0.set<prf::net::cfg::UsbMode>("from-pool"));
    REQUIRE(us0.set<prf::net::cfg::UsbPool>("pool1"));
    REQUIRE(usb2.set<prf::net::cfg::UsbMode>("from-pool"));
    REQUIRE(usb2.set<prf::net::cfg::UsbPool>("pool1"));

    prf::net::Ipv4NetifConfig usb1_cfg{};
    prf::net::Ipv4NetifConfig usb2_cfg{};
    REQUIRE(prf::net::build_usb_ipv4_config(&us0, &pool_manager, &usb1_cfg));
    REQUIRE(prf::net::build_usb_ipv4_config(&usb2, &pool_manager, &usb2_cfg));
    CHECK(usb1_cfg.valid);
    CHECK(usb2_cfg.valid);
    CHECK(usb1_cfg.ip_start != usb2_cfg.ip_start);

    std::filesystem::remove_all(root);
}
