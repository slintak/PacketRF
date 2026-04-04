#include <chrono>
#include <filesystem>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "net/eth/dhcp_binding_registry.hpp"
#include "net/interface_config.hpp"

namespace {

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("net_eth_binding_registry_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

class FakeBindingSource final : public prf::net::eth::IEthBindingSnapshotSource {
public:
    prf::net::eth::EthNetifBindingSnapshot snapshot{};
    bool fail = false;

    bool binding_snapshot(prf::net::eth::EthNetifBindingSnapshot* const out) const override {
        if (out == nullptr || fail) {
            return false;
        }
        *out = snapshot;
        return true;
    }
};

}  // namespace

TEST_CASE("eth_dhcp_binding_registry.lookup_supports_usb_and_eth") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::UsbConfigSection usb(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    prf::net::cfg::EthConfigSection eth(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(usb.valid());
    REQUIRE(eth.valid());
    REQUIRE(usb.set<prf::net::cfg::UsbMode>("from-pool"));
    REQUIRE(eth.set<prf::net::cfg::EthMode>("static"));

    FakeBindingSource usb_source{};
    usb_source.snapshot.valid = true;
    usb_source.snapshot.lwip_netif = reinterpret_cast<netif*>(0x100u);
    usb_source.snapshot.ip = 0x0A0A0002u;
    usb_source.snapshot.subnet_mask = 0xFFFFFF00u;
    usb_source.snapshot.link_up = true;
    usb_source.snapshot.revision = 10u;

    FakeBindingSource eth_source{};
    eth_source.snapshot.valid = true;
    eth_source.snapshot.lwip_netif = reinterpret_cast<netif*>(0x200u);
    eth_source.snapshot.ip = 0xC0A80002u;
    eth_source.snapshot.subnet_mask = 0xFFFFFF00u;
    eth_source.snapshot.link_up = false;
    eth_source.snapshot.revision = 20u;

    prf::net::eth::DhcpBindingRegistry registry{};
    REQUIRE(registry.register_usb("us0", &usb, &usb_source));
    REQUIRE(registry.register_eth("et1", &eth, &eth_source));

    prf::net::dhcps::BoundDhcpInterface bound{};
    REQUIRE(registry.snapshot_bound_interface("us0", &bound));
    REQUIRE(bound.valid);
    CHECK(bound.name == "us0");
    CHECK(bound.ipv4 == 0x0A0A0002u);
    CHECK(bound.link_up);
    CHECK(bound.revision == 10u);

    REQUIRE(registry.snapshot_bound_interface("et1", &bound));
    REQUIRE(bound.valid);
    CHECK(bound.name == "et1");
    CHECK(bound.ipv4 == 0xC0A80002u);
    CHECK_FALSE(bound.link_up);
    CHECK(bound.revision == 20u);

    std::filesystem::remove_all(root);
}

TEST_CASE("eth_dhcp_binding_registry.disabled_interface_reports_not_bound") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::EthConfigSection eth(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(eth.valid());
    REQUIRE(eth.set<prf::net::cfg::EthMode>("disabled"));

    FakeBindingSource eth_source{};
    eth_source.snapshot.valid = true;
    eth_source.snapshot.lwip_netif = reinterpret_cast<netif*>(0x200u);
    eth_source.snapshot.ip = 0xC0A80002u;

    prf::net::eth::DhcpBindingRegistry registry{};
    REQUIRE(registry.register_eth("et1", &eth, &eth_source));

    prf::net::dhcps::BoundDhcpInterface bound{};
    REQUIRE(registry.snapshot_bound_interface("et1", &bound));
    CHECK_FALSE(bound.valid);
    CHECK(bound.name == "et1");

    std::filesystem::remove_all(root);
}

TEST_CASE("eth_dhcp_binding_registry.unknown_iface_and_revision_update") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::UsbConfigSection usb(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    REQUIRE(usb.valid());
    REQUIRE(usb.set<prf::net::cfg::UsbMode>("dhcp"));

    FakeBindingSource usb_source{};
    usb_source.snapshot.valid = true;
    usb_source.snapshot.lwip_netif = reinterpret_cast<netif*>(0x100u);
    usb_source.snapshot.ip = 0x0A0A0002u;
    usb_source.snapshot.subnet_mask = 0xFFFFFF00u;
    usb_source.snapshot.revision = 1u;

    prf::net::eth::DhcpBindingRegistry registry{};
    REQUIRE(registry.register_usb("us0", &usb, &usb_source));

    prf::net::dhcps::BoundDhcpInterface bound{};
    REQUIRE(registry.snapshot_bound_interface("eth9", &bound));
    CHECK_FALSE(bound.valid);
    CHECK(bound.name.empty());

    REQUIRE(registry.snapshot_bound_interface("us0", &bound));
    CHECK(bound.revision == 1u);

    usb_source.snapshot.revision = 2u;
    REQUIRE(registry.snapshot_bound_interface("us0", &bound));
    CHECK(bound.revision == 2u);

    std::filesystem::remove_all(root);
}

TEST_CASE("eth_dhcp_binding_registry.owns_interface_name_storage") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::EthConfigSection eth(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(eth.valid());
    REQUIRE(eth.set<prf::net::cfg::EthMode>("static"));

    FakeBindingSource source{};
    source.snapshot.valid = true;
    source.snapshot.lwip_netif = reinterpret_cast<netif*>(0x300u);
    source.snapshot.ip = 0xC0A80005u;
    source.snapshot.subnet_mask = 0xFFFFFF00u;
    source.snapshot.revision = 9u;

    prf::net::eth::DhcpBindingRegistry registry{};
    std::string iface_name = "et1";
    REQUIRE(registry.register_eth(iface_name, &eth, &source));
    iface_name.assign("mutated-temp-name");

    prf::net::dhcps::BoundDhcpInterface bound{};
    REQUIRE(registry.snapshot_bound_interface("et1", &bound));
    REQUIRE(bound.valid);
    CHECK(bound.name == "et1");
    CHECK(bound.ipv4 == 0xC0A80005u);

    std::filesystem::remove_all(root);
}

TEST_CASE("eth_dhcp_binding_registry.generic_register_interface_path_binds_usb_and_eth") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::UsbConfigSection usb(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    prf::net::cfg::EthConfigSection eth(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(usb.valid());
    REQUIRE(eth.valid());
    REQUIRE(usb.set<prf::net::cfg::UsbMode>("from-pool"));
    REQUIRE(eth.set<prf::net::cfg::EthMode>("static"));

    FakeBindingSource usb_source{};
    usb_source.snapshot.valid = true;
    usb_source.snapshot.lwip_netif = reinterpret_cast<netif*>(0x123u);
    usb_source.snapshot.ip = 0x0A0A0005u;
    usb_source.snapshot.subnet_mask = 0xFFFFFF00u;

    FakeBindingSource eth_source{};
    eth_source.snapshot.valid = true;
    eth_source.snapshot.lwip_netif = reinterpret_cast<netif*>(0x456u);
    eth_source.snapshot.ip = 0xC0A80009u;
    eth_source.snapshot.subnet_mask = 0xFFFFFF00u;

    prf::net::eth::DhcpBindingRegistry registry{};
    REQUIRE(registry.register_interface("us0", &usb, &usb_source));
    REQUIRE(registry.register_interface("et1", &eth, &eth_source));
    CHECK_FALSE(registry.register_interface("bad0", &eth, nullptr, &eth_source));

    prf::net::dhcps::BoundDhcpInterface bound{};
    REQUIRE(registry.snapshot_bound_interface("us0", &bound));
    CHECK(bound.valid);
    CHECK(bound.ipv4 == 0x0A0A0005u);
    REQUIRE(registry.snapshot_bound_interface("et1", &bound));
    CHECK(bound.valid);
    CHECK(bound.ipv4 == 0xC0A80009u);

    std::filesystem::remove_all(root);
}
