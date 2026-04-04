#include <chrono>
#include <filesystem>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "net/pool/pool_manager.hpp"

namespace {

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("net_pool_manager_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

prf::net::pool::cfg::PoolConfigSection make_static_pool(
    prf::config::ConfigStore& store,
    const std::string& name,
    const uint64_t max_allocations = 8u
) {
    prf::net::pool::cfg::PoolConfigSection section(store.open_section(prf::net::pool::cfg::make_pool_section_schema(name)));
    CHECK(section.valid());
    CHECK(section.set<prf::net::pool::cfg::PoolEnabled>(true));
    CHECK(section.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    CHECK(section.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    CHECK(section.set<prf::net::pool::cfg::PoolIpStart>(0xC0A80110u));
    CHECK(section.set<prf::net::pool::cfg::PoolIpSize>(8u));
    CHECK(section.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));
    CHECK(section.set<prf::net::pool::cfg::PoolGatewayActive>(true));
    CHECK(section.set<prf::net::pool::cfg::PoolGateway>(0xC0A80101u));
    CHECK(section.set<prf::net::pool::cfg::PoolDnsActive>(true));
    CHECK(section.set<prf::net::pool::cfg::PoolDnsServer>(0xC0A80101u));
    CHECK(section.set<prf::net::pool::cfg::PoolMaxAllocations>(max_allocations));
    return section;
}

prf::net::pool::cfg::PoolConfigSection make_dynamic_pool(
    prf::config::ConfigStore& store,
    const std::string& name,
    const uint64_t max_allocations = 8u
) {
    prf::net::pool::cfg::PoolConfigSection section(store.open_section(prf::net::pool::cfg::make_pool_section_schema(name)));
    CHECK(section.valid());
    CHECK(section.set<prf::net::pool::cfg::PoolEnabled>(true));
    CHECK(section.set<prf::net::pool::cfg::PoolTypeKey>("dynamic"));
    CHECK(section.set<prf::net::pool::cfg::PoolSourceInterface>("np2"));
    CHECK(section.set<prf::net::pool::cfg::PoolMaxAllocations>(max_allocations));
    return section;
}

prf::net::pool::PoolClientIdentity client(const std::string_view id) {
    prf::net::pool::PoolClientIdentity out{};
    CHECK(prf::net::pool::make_pool_client_identity(id, &out));
    return out;
}

}  // namespace

TEST_CASE("pool_manager.static_pool_allocates_sequentially_and_reuses_client_binding") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    auto pool1 = make_static_pool(store, "pool1");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> sections{{&pool1}};

    prf::net::pool::Ipv4PoolManager manager;
    REQUIRE(manager.init(sections));

    prf::net::pool::PoolAllocation a{};
    prf::net::pool::PoolAllocation b{};
    REQUIRE(manager.acquire_committed("pool1", client("us0"), 1u, UINT64_MAX, &a));
    REQUIRE(manager.acquire_committed("pool1", client("us0"), 1u, UINT64_MAX, &b));
    CHECK(a.ip_start == 0xC0A80110u);
    CHECK(b.ip_start == a.ip_start);

    REQUIRE(manager.acquire_committed("pool1", client("ppp1"), 2u, UINT64_MAX, &b));
    CHECK(b.ip_start == 0xC0A80111u);
    CHECK(b.ip_count == 2u);

    std::filesystem::remove_all(root);
}

TEST_CASE("pool_manager.offer_commit_release_and_timeout_flow_works") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    auto pool1 = make_static_pool(store, "pool1");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> sections{{&pool1}};

    prf::net::pool::Ipv4PoolManager manager;
    REQUIRE(manager.init(sections));

    prf::net::pool::PoolAllocation offer{};
    REQUIRE(manager.offer_temporary("pool1", client("dhcp-a"), 1u, 100u, &offer));
    prf::net::pool::PoolAllocation other{};
    REQUIRE(manager.acquire_committed("pool1", client("us0"), 1u, UINT64_MAX, &other));
    CHECK(other.ip_start != offer.ip_start);
    REQUIRE(manager.commit_offer("pool1", client("dhcp-a"), offer.ip_start, 200u, &offer));
    CHECK(offer.state == prf::net::pool::PoolAllocationState::Committed);
    REQUIRE(manager.renew_allocation("pool1", client("dhcp-a"), 250u));
    manager.service_timeouts(251u);
    CHECK(manager.list_allocations("pool1", nullptr, 0u) == 1u);

    REQUIRE(manager.acquire_committed("pool1", client("us0"), 1u, UINT64_MAX, &offer));
    REQUIRE(manager.release_allocation("pool1", client("us0")));
    CHECK(manager.list_allocations("pool1", nullptr, 0u) == 0u);

    std::filesystem::remove_all(root);
}

TEST_CASE("pool_manager.dynamic_pool_activates_from_source_and_reserves_interface_ip") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    auto pool1 = make_dynamic_pool(store, "pool1");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> sections{{&pool1}};

    prf::net::pool::Ipv4PoolManager manager;
    REQUIRE(manager.init(sections));

    prf::net::pool::PoolSnapshot snapshot{};
    REQUIRE(manager.snapshot_pool("pool1", &snapshot));
    CHECK(snapshot.configured);
    CHECK_FALSE(snapshot.valid);

    prf::net::pool::PoolSourceSnapshot source{};
    source.valid = true;
    source.source_revision = 7u;
    source.ip_start = 0x0A0A0001u;
    source.ip_size = 4u;
    source.subnet_mask = 0xFFFFFF00u;
    source.gateway_active = true;
    source.gateway = 0x0A0A0001u;
    source.interface_ip_valid = true;
    source.interface_ip = 0x0A0A0002u;
    REQUIRE(manager.publish_source_snapshot("np2", source));
    REQUIRE(manager.snapshot_pool("pool1", &snapshot));
    CHECK(snapshot.valid);
    CHECK(snapshot.generation == 2u);

    prf::net::pool::PoolAllocation alloc{};
    REQUIRE(manager.acquire_committed("pool1", client("us0"), 1u, UINT64_MAX, &alloc));
    CHECK(alloc.ip_start == 0x0A0A0001u);

    std::array<prf::net::pool::PoolAllocationEntryView, 4> entries{};
    const size_t count = manager.list_allocations("pool1", entries.data(), entries.size());
    CHECK(count == 2u);

    source.ip_start = 0x0A0A0010u;
    source.interface_ip = 0x0A0A0011u;
    REQUIRE(manager.publish_source_snapshot("np2", source));
    REQUIRE(manager.snapshot_pool("pool1", &snapshot));
    CHECK(snapshot.generation == 3u);
    CHECK(manager.list_allocations("pool1", nullptr, 0u) == 1u);

    REQUIRE(manager.clear_source_snapshot("np2"));
    REQUIRE(manager.snapshot_pool("pool1", &snapshot));
    CHECK_FALSE(snapshot.valid);

    std::filesystem::remove_all(root);
}

TEST_CASE("pool_manager.acquire_committed_with_snapshot_returns_matching_generation") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    auto pool1 = make_dynamic_pool(store, "pool1");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> sections{{&pool1}};

    prf::net::pool::Ipv4PoolManager manager;
    REQUIRE(manager.init(sections));

    prf::net::pool::PoolSourceSnapshot source{};
    source.valid = true;
    source.ip_start = 0x0A0A0001u;
    source.ip_size = 8u;
    source.subnet_mask = 0xFFFFFF00u;
    source.interface_ip_valid = true;
    source.interface_ip = 0x0A0A0002u;
    REQUIRE(manager.publish_source_snapshot("np2", source));

    prf::net::pool::PoolAllocation allocation{};
    prf::net::pool::PoolSnapshot snapshot{};
    REQUIRE(manager.acquire_committed_with_snapshot("pool1", client("us0"), 1u, UINT64_MAX, &allocation, &snapshot));
    CHECK(snapshot.valid);
    CHECK(allocation.valid);
    CHECK(allocation.generation == snapshot.generation);

    std::filesystem::remove_all(root);
}

TEST_CASE("pool_manager.init_rejects_total_allocation_budget_above_static_storage_limit") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    auto pool1 = make_static_pool(store, "pool1", 64u);
    auto pool2 = make_static_pool(store, "pool2", 64u);
    auto pool3 = make_static_pool(store, "pool3", 1u);
    std::array<prf::net::pool::cfg::PoolConfigSection*, 3> sections{{&pool1, &pool2, &pool3}};

    prf::net::pool::Ipv4PoolManager manager;
    CHECK_FALSE(manager.init(sections));

    std::filesystem::remove_all(root);
}

TEST_CASE("pool_manager.rejects_live_max_allocations_change_after_init") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);
    auto pool1 = make_static_pool(store, "pool1", 8u);
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> sections{{&pool1}};

    prf::net::pool::Ipv4PoolManager manager;
    REQUIRE(manager.init(sections));

    prf::net::pool::PoolSnapshot snapshot{};
    REQUIRE(manager.snapshot_pool("pool1", &snapshot));
    REQUIRE(pool1.set<prf::net::pool::cfg::PoolMaxAllocations>(4u));

    CHECK_FALSE(manager.snapshot_pool("pool1", &snapshot));

    prf::net::pool::PoolAllocation allocation{};
    CHECK_FALSE(manager.acquire_committed("pool1", client("us0"), 1u, UINT64_MAX, &allocation));

    std::filesystem::remove_all(root);
}

TEST_CASE("pool_manager.classify_ip_against_pool_distinguishes_range_and_subnet") {
    prf::net::pool::PoolSnapshot snapshot{};
    snapshot.valid = true;
    snapshot.ip_start = 0xC0A80020u;      // 192.168.0.32
    snapshot.ip_size = 33u;               // ..64
    snapshot.subnet_mask = 0xFFFFFF00u;   // /24

    CHECK(
        prf::net::pool::classify_ip_against_pool(snapshot, 0xC0A80020u) ==
        prf::net::pool::PoolIpClass::InRange
    );
    CHECK(
        prf::net::pool::classify_ip_against_pool(snapshot, 0xC0A80040u) ==
        prf::net::pool::PoolIpClass::InRange
    );
    CHECK(
        prf::net::pool::classify_ip_against_pool(snapshot, 0xC0A80001u) ==
        prf::net::pool::PoolIpClass::InSubnetOutOfRange
    );
    CHECK(
        prf::net::pool::classify_ip_against_pool(snapshot, 0xC0A80080u) ==
        prf::net::pool::PoolIpClass::InSubnetOutOfRange
    );
    CHECK(
        prf::net::pool::classify_ip_against_pool(snapshot, 0xC0A80101u) ==
        prf::net::pool::PoolIpClass::OutsideSubnet
    );
}
