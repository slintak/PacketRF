#include <array>
#include <chrono>
#include <filesystem>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "net/interface_config.hpp"
#include "net/parp/route_policy_builder.hpp"
#include "net/pool/pool_manager.hpp"

namespace {

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("net_parp_route_policy_builder_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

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

TEST_CASE("parp_route_policy_builder.empty_when_no_relevant_instance") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::EthConfigSection eth(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(eth.valid());
    REQUIRE(eth.set<prf::net::cfg::EthParpMode>("standard"));

    prf::net::parp::ParpRoutePolicyBuilder builder{};
    builder.set_eth_config(&eth);

    prf::net::parp::ParpRoutePolicySnapshot snapshot{};
    REQUIRE(builder.build_route_policy_snapshot(&snapshot));
    CHECK(snapshot.state == prf::net::parp::ParpRoutePolicySnapshot::State::Empty);
    CHECK(snapshot.rule_count == 0u);
    CHECK(snapshot.invalid_reason == prf::net::parp::ParpRoutePolicyInvalidReason::None);

    std::filesystem::remove_all(root);
}

TEST_CASE("parp_route_policy_builder.ready_for_valid_proxy_out_of_range") {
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

    prf::net::cfg::EthConfigSection eth(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(eth.valid());
    REQUIRE(eth.set<prf::net::cfg::EthParpMode>("proxy"));
    REQUIRE(eth.set<prf::net::cfg::EthParpPool>("pool1"));
    REQUIRE(eth.set<prf::net::cfg::EthParpMatch>("out-of-range"));
    REQUIRE(eth.set<prf::net::cfg::EthParpTargetInterface>("np2"));

    prf::net::parp::ParpRoutePolicyBuilder builder{};
    builder.set_eth_config(&eth);
    builder.set_pool_manager(&pool_manager);

    prf::net::parp::ParpRoutePolicySnapshot snapshot{};
    REQUIRE(builder.build_route_policy_snapshot(&snapshot));
    REQUIRE(snapshot.state == prf::net::parp::ParpRoutePolicySnapshot::State::Ready);
    REQUIRE(snapshot.rule_count == 1u);
    CHECK(prf::net::parp::decode_netif_name(snapshot.rules[0].ingress_interface) == "et1");
    CHECK(prf::net::parp::decode_netif_name(snapshot.rules[0].target_interface) == "np2");
    CHECK(snapshot.rules[0].pool_snapshot.ip_start == 0xC0A80040u);
    CHECK(snapshot.rules[0].pool_snapshot.ip_size == 8u);

    std::filesystem::remove_all(root);
}

TEST_CASE("parp_route_policy_builder.ignores_in_range_mode_for_route_hook") {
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
    REQUIRE(pool_manager.publish_source_snapshot("np2", source));

    prf::net::cfg::EthConfigSection eth(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(eth.valid());
    REQUIRE(eth.set<prf::net::cfg::EthParpMode>("proxy"));
    REQUIRE(eth.set<prf::net::cfg::EthParpPool>("pool1"));
    REQUIRE(eth.set<prf::net::cfg::EthParpMatch>("in-range"));
    REQUIRE(eth.set<prf::net::cfg::EthParpTargetInterface>("np2"));

    prf::net::parp::ParpRoutePolicyBuilder builder{};
    builder.set_eth_config(&eth);
    builder.set_pool_manager(&pool_manager);

    prf::net::parp::ParpRoutePolicySnapshot snapshot{};
    REQUIRE(builder.build_route_policy_snapshot(&snapshot));
    CHECK(snapshot.state == prf::net::parp::ParpRoutePolicySnapshot::State::Empty);
    CHECK(snapshot.rule_count == 0u);

    std::filesystem::remove_all(root);
}

TEST_CASE("parp_route_policy_builder.invalid_on_relevant_broken_config") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::EthConfigSection eth(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(eth.valid());
    REQUIRE(eth.set<prf::net::cfg::EthParpMode>("proxy"));
    REQUIRE(eth.set<prf::net::cfg::EthParpPool>("pool1"));
    REQUIRE(eth.set<prf::net::cfg::EthParpMatch>("out-of-range"));
    REQUIRE(eth.set<prf::net::cfg::EthParpTargetInterface>("missing0"));

    prf::net::parp::ParpRoutePolicyBuilder builder{};
    builder.set_eth_config(&eth);

    prf::net::parp::ParpRoutePolicySnapshot snapshot{};
    REQUIRE(builder.build_route_policy_snapshot(&snapshot));
    CHECK(snapshot.state == prf::net::parp::ParpRoutePolicySnapshot::State::Invalid);
    CHECK(snapshot.invalid_reason == prf::net::parp::ParpRoutePolicyInvalidReason::StructuralConfigInvalid);

    std::filesystem::remove_all(root);
}

TEST_CASE("parp_route_policy_builder.rebuild_reflects_current_pool_snapshot") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    auto pool1 = make_pool(store, "pool1");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool1}};
    prf::net::pool::Ipv4PoolManager pool_manager{};
    REQUIRE(pool_manager.init(pools));

    prf::net::cfg::EthConfigSection eth(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(eth.valid());
    REQUIRE(eth.set<prf::net::cfg::EthParpMode>("proxy"));
    REQUIRE(eth.set<prf::net::cfg::EthParpPool>("pool1"));
    REQUIRE(eth.set<prf::net::cfg::EthParpMatch>("out-of-range"));
    REQUIRE(eth.set<prf::net::cfg::EthParpTargetInterface>("np2"));

    prf::net::parp::ParpRoutePolicyBuilder builder{};
    builder.set_eth_config(&eth);
    builder.set_pool_manager(&pool_manager);

    prf::net::pool::PoolSourceSnapshot source{};
    source.valid = true;
    source.ip_start = 0xC0A80040u;
    source.ip_size = 8u;
    source.subnet_mask = 0xFFFFFF00u;
    REQUIRE(pool_manager.publish_source_snapshot("np2", source));

    prf::net::parp::ParpRoutePolicySnapshot first{};
    REQUIRE(builder.build_route_policy_snapshot(&first));
    REQUIRE(first.state == prf::net::parp::ParpRoutePolicySnapshot::State::Ready);
    REQUIRE(first.rule_count == 1u);
    CHECK(first.rules[0].pool_snapshot.ip_start == 0xC0A80040u);
    CHECK(first.rules[0].pool_snapshot.ip_size == 8u);

    source.ip_start = 0xC0A80080u;
    source.ip_size = 16u;
    REQUIRE(pool_manager.publish_source_snapshot("np2", source));

    prf::net::parp::ParpRoutePolicySnapshot second{};
    REQUIRE(builder.build_route_policy_snapshot(&second));
    REQUIRE(second.state == prf::net::parp::ParpRoutePolicySnapshot::State::Ready);
    REQUIRE(second.rule_count == 1u);
    CHECK(second.rules[0].pool_snapshot.ip_start == 0xC0A80080u);
    CHECK(second.rules[0].pool_snapshot.ip_size == 16u);

    std::filesystem::remove_all(root);
}
