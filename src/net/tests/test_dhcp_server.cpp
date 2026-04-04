#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "net/dhcps/dhcp_server.hpp"
#include "net/dhcps/dhcp_wire.hpp"

namespace {

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const auto dir = std::filesystem::temp_directory_path() / ("dhcps_runtime_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

std::vector<uint8_t> make_request(
    const prf::net::dhcps::wire::MessageType type,
    const uint32_t xid,
    const std::array<uint8_t, 6>& mac,
    const uint32_t requested_ip = 0u
) {
    std::vector<uint8_t> bytes(240u, 0u);
    bytes[0] = 1u;
    bytes[1] = 1u;
    bytes[2] = 6u;
    bytes[4] = static_cast<uint8_t>((xid >> 24) & 0xFFu);
    bytes[5] = static_cast<uint8_t>((xid >> 16) & 0xFFu);
    bytes[6] = static_cast<uint8_t>((xid >> 8) & 0xFFu);
    bytes[7] = static_cast<uint8_t>(xid & 0xFFu);
    bytes[10] = 0x80u;
    bytes[11] = 0x00u;
    for (size_t i = 0; i < mac.size(); ++i) {
        bytes[28u + i] = mac[i];
    }
    bytes[236] = 0x63u;
    bytes[237] = 0x82u;
    bytes[238] = 0x53u;
    bytes[239] = 0x63u;
    bytes.push_back(53u);
    bytes.push_back(1u);
    bytes.push_back(static_cast<uint8_t>(type));
    bytes.push_back(61u);
    bytes.push_back(3u);
    bytes.push_back(1u);
    bytes.push_back(2u);
    bytes.push_back(3u);
    if (requested_ip != 0u) {
        bytes.push_back(50u);
        bytes.push_back(4u);
        bytes.push_back(static_cast<uint8_t>((requested_ip >> 24) & 0xFFu));
        bytes.push_back(static_cast<uint8_t>((requested_ip >> 16) & 0xFFu));
        bytes.push_back(static_cast<uint8_t>((requested_ip >> 8) & 0xFFu));
        bytes.push_back(static_cast<uint8_t>(requested_ip & 0xFFu));
    }
    bytes.push_back(12u);
    bytes.push_back(7u);
    bytes.insert(bytes.end(), {'h', 'o', 's', 't', ' ', '1', '!'});
    bytes.push_back(255u);
    return bytes;
}

bool find_option_u32_be(const std::array<uint8_t, prf::net::dhcps::wire::kMaxReplyBytes>& bytes, const size_t size, const uint8_t option, uint32_t* const out) {
    if (out == nullptr || size <= 240u) {
        return false;
    }
    size_t index = 240u;
    while (index < size) {
        const uint8_t code = bytes[index++];
        if (code == 255u) {
            return false;
        }
        if (code == 0u) {
            continue;
        }
        if (index >= size) {
            return false;
        }
        const uint8_t len = bytes[index++];
        if (index + len > size) {
            return false;
        }
        if (code == option && len == 4u) {
            *out = (static_cast<uint32_t>(bytes[index]) << 24) |
                   (static_cast<uint32_t>(bytes[index + 1u]) << 16) |
                   (static_cast<uint32_t>(bytes[index + 2u]) << 8) |
                   static_cast<uint32_t>(bytes[index + 3u]);
            return true;
        }
        index += len;
    }
    return false;
}

class FakeBindingProvider final : public prf::net::dhcps::IDhcpInterfaceBindingProvider {
public:
    prf::net::dhcps::BoundDhcpInterface snapshot{};

    bool snapshot_bound_interface(std::string_view iface_name, prf::net::dhcps::BoundDhcpInterface* const out) override {
        if (out == nullptr) {
            return false;
        }
        *out = {};
        if (iface_name == "us0") {
            *out = snapshot;
        }
        return true;
    }
};

}  // namespace

TEST_CASE("dhcp_server.runtime_handles_offer_ack_and_release") {
    const auto root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::pool::cfg::PoolConfigSection pool_section(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool1")));
    REQUIRE(pool_section.valid());
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolIpStart>(0xC0A80120u));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolIpSize>(8u));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));

    prf::net::dhcps::cfg::DhcpServerConfigSection dhcp_section(store.open_section(prf::net::dhcps::cfg::make_dhcp_server_section_schema("dhcps1")));
    REQUIRE(dhcp_section.valid());
    REQUIRE(dhcp_section.set<prf::net::dhcps::cfg::DhcpPool>("pool1"));

    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool_section}};
    prf::net::pool::Ipv4PoolManager pool_manager{};
    REQUIRE(pool_manager.init(pools));

    FakeBindingProvider bindings{};
    bindings.snapshot.valid = true;
    bindings.snapshot.name = "us0";
    bindings.snapshot.lwip_netif = reinterpret_cast<netif*>(0x1);
    bindings.snapshot.ipv4 = 0xC0A80101u;
    bindings.snapshot.subnet_mask = 0xFFFFFF00u;
    bindings.snapshot.link_up = true;

    prf::net::dhcps::DhcpServerManager manager{};
    std::array<prf::net::dhcps::cfg::DhcpServerConfigSection*, 1> servers{{&dhcp_section}};
    REQUIRE(manager.init(servers, pool_manager, bindings));
    manager.service(1000u);

    prf::net::dhcps::ServerStatusSnapshot status{};
    REQUIRE(manager.snapshot_server("dhcps1", &status));
    CHECK(status.runtime_active);

    REQUIRE(manager.handle_test_packet("dhcps1", make_request(prf::net::dhcps::wire::MessageType::Discover, 1u, {2, 3, 4, 5, 6, 7}), 2000u));
    prf::net::dhcps::TestTxPacket tx{};
    REQUIRE(manager.take_last_test_tx("dhcps1", &tx));
    CHECK(tx.valid);
    CHECK(tx.destination_broadcast);
    CHECK(tx.destination_ip == prf::net::dhcps::wire::kBroadcastIpv4);
    uint32_t router_offer = 0u;
    REQUIRE(find_option_u32_be(tx.bytes, tx.size, 3u, &router_offer));
    CHECK(router_offer == bindings.snapshot.ipv4);

    std::array<prf::net::dhcps::LeaseView, 8> leases{};
    REQUIRE(manager.list_leases("dhcps1", leases.data(), leases.size(), 2500u) == 1u);
    CHECK(leases[0].state == prf::net::pool::PoolAllocationState::Offered);
    const uint32_t offered_ip = leases[0].ip;

    REQUIRE(manager.handle_test_packet("dhcps1", make_request(prf::net::dhcps::wire::MessageType::Request, 2u, {2, 3, 4, 5, 6, 7}, offered_ip), 3000u));
    REQUIRE(manager.take_last_test_tx("dhcps1", &tx));
    CHECK(tx.destination_broadcast);
    CHECK(tx.destination_ip == prf::net::dhcps::wire::kBroadcastIpv4);
    uint32_t router_ack = 0u;
    REQUIRE(find_option_u32_be(tx.bytes, tx.size, 3u, &router_ack));
    CHECK(router_ack == bindings.snapshot.ipv4);
    REQUIRE(manager.list_leases("dhcps1", leases.data(), leases.size(), 3500u) == 1u);
    CHECK(leases[0].state == prf::net::pool::PoolAllocationState::Committed);
    CHECK(leases[0].hostname == "host-1-");

    REQUIRE(manager.handle_test_packet("dhcps1", make_request(prf::net::dhcps::wire::MessageType::Release, 3u, {2, 3, 4, 5, 6, 7}), 4000u));
    CHECK(manager.list_leases("dhcps1", leases.data(), leases.size(), 4500u) == 0u);

    std::filesystem::remove_all(root);
}

TEST_CASE("dhcp_server.releases_committed_leases_when_binding_disappears_without_dhcp_config_change") {
    const auto root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::pool::cfg::PoolConfigSection pool_section(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool1")));
    REQUIRE(pool_section.valid());
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolIpStart>(0xC0A80120u));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolIpSize>(8u));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));

    prf::net::dhcps::cfg::DhcpServerConfigSection dhcp_section(store.open_section(prf::net::dhcps::cfg::make_dhcp_server_section_schema("dhcps1")));
    REQUIRE(dhcp_section.valid());
    REQUIRE(dhcp_section.set<prf::net::dhcps::cfg::DhcpPool>("pool1"));

    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool_section}};
    prf::net::pool::Ipv4PoolManager pool_manager{};
    REQUIRE(pool_manager.init(pools));

    FakeBindingProvider bindings{};
    bindings.snapshot.valid = true;
    bindings.snapshot.name = "us0";
    bindings.snapshot.lwip_netif = reinterpret_cast<netif*>(0x1);
    bindings.snapshot.ipv4 = 0xC0A80101u;
    bindings.snapshot.subnet_mask = 0xFFFFFF00u;
    bindings.snapshot.link_up = true;
    bindings.snapshot.revision = 1u;

    prf::net::dhcps::DhcpServerManager manager{};
    std::array<prf::net::dhcps::cfg::DhcpServerConfigSection*, 1> servers{{&dhcp_section}};
    REQUIRE(manager.init(servers, pool_manager, bindings));
    manager.service(1000u);

    REQUIRE(manager.handle_test_packet("dhcps1", make_request(prf::net::dhcps::wire::MessageType::Discover, 1u, {2, 3, 4, 5, 6, 7}), 2000u));
    prf::net::dhcps::TestTxPacket tx{};
    REQUIRE(manager.take_last_test_tx("dhcps1", &tx));

    std::array<prf::net::dhcps::LeaseView, 8> leases{};
    REQUIRE(manager.list_leases("dhcps1", leases.data(), leases.size(), 2500u) == 1u);
    const uint32_t offered_ip = leases[0].ip;

    REQUIRE(manager.handle_test_packet("dhcps1", make_request(prf::net::dhcps::wire::MessageType::Request, 2u, {2, 3, 4, 5, 6, 7}, offered_ip), 3000u));
    REQUIRE(manager.take_last_test_tx("dhcps1", &tx));
    REQUIRE(manager.list_leases("dhcps1", leases.data(), leases.size(), 3500u) == 1u);
    CHECK(leases[0].state == prf::net::pool::PoolAllocationState::Committed);

    bindings.snapshot = {};
    manager.service(4000u);

    prf::net::dhcps::ServerStatusSnapshot status{};
    REQUIRE(manager.snapshot_server("dhcps1", &status));
    CHECK_FALSE(status.runtime_active);
    CHECK_FALSE(status.interface_valid);
    CHECK(manager.list_leases("dhcps1", leases.data(), leases.size(), 4500u) == 0u);

    std::filesystem::remove_all(root);
}

TEST_CASE("dhcp_server.keeps_runtime_active_when_only_binding_revision_changes") {
    const auto root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::pool::cfg::PoolConfigSection pool_section(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool1")));
    REQUIRE(pool_section.valid());
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolIpStart>(0xC0A80120u));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolIpSize>(8u));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));

    prf::net::dhcps::cfg::DhcpServerConfigSection dhcp_section(store.open_section(prf::net::dhcps::cfg::make_dhcp_server_section_schema("dhcps1")));
    REQUIRE(dhcp_section.valid());
    REQUIRE(dhcp_section.set<prf::net::dhcps::cfg::DhcpPool>("pool1"));

    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool_section}};
    prf::net::pool::Ipv4PoolManager pool_manager{};
    REQUIRE(pool_manager.init(pools));

    FakeBindingProvider bindings{};
    bindings.snapshot.valid = true;
    bindings.snapshot.name = "us0";
    bindings.snapshot.lwip_netif = reinterpret_cast<netif*>(0x1);
    bindings.snapshot.ipv4 = 0xC0A80101u;
    bindings.snapshot.subnet_mask = 0xFFFFFF00u;
    bindings.snapshot.link_up = true;
    bindings.snapshot.revision = 1u;

    prf::net::dhcps::DhcpServerManager manager{};
    std::array<prf::net::dhcps::cfg::DhcpServerConfigSection*, 1> servers{{&dhcp_section}};
    REQUIRE(manager.init(servers, pool_manager, bindings));
    manager.service(1000u);

    REQUIRE(manager.handle_test_packet("dhcps1", make_request(prf::net::dhcps::wire::MessageType::Discover, 1u, {2, 3, 4, 5, 6, 7}), 2000u));
    std::array<prf::net::dhcps::LeaseView, 8> leases{};
    REQUIRE(manager.list_leases("dhcps1", leases.data(), leases.size(), 2500u) == 1u);
    const uint32_t offered_ip = leases[0].ip;

    bindings.snapshot.revision = 2u;
    manager.service(3000u);

    prf::net::dhcps::ServerStatusSnapshot status{};
    REQUIRE(manager.snapshot_server("dhcps1", &status));
    CHECK(status.runtime_active);
    CHECK(status.interface_valid);

    REQUIRE(manager.handle_test_packet("dhcps1", make_request(prf::net::dhcps::wire::MessageType::Request, 2u, {2, 3, 4, 5, 6, 7}, offered_ip), 3500u));

    std::filesystem::remove_all(root);
}
