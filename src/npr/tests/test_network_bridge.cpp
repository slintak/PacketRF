#include <catch2/catch_test_macros.hpp>

#include "net/lwip/runtime.hpp"
#include "npr/network_config.hpp"
#include "npr/runtime/network_bridge.hpp"

namespace {

}  // namespace

namespace npr::rf {

bool NprRuntime::network_config_snapshot(NprNetworkConfig* const /*out*/) const {
    return false;
}

bool NprRuntime::enqueue_ipv4_uplink(const uint8_t* const /*packet*/, const size_t /*packet_size*/) {
    return false;
}

bool NprRuntime::dequeue_ipv4_downlink(
    uint8_t* const /*out*/,
    const size_t /*out_capacity*/,
    size_t* const /*out_size*/
) {
    return false;
}

}  // namespace npr::rf

TEST_CASE("network_bridge.build_netif_config_from_runtime_snapshot_maps_fields") {
    npr::rf::NprNetworkConfig cfg{};
    cfg.valid = true;
    cfg.revision = 42u;
    cfg.ip_start = 0xC0A82B20u;
    cfg.modem_ip = 0xC0A82B1Fu;
    cfg.subnet_mask = 0xFFFFFF00u;
    cfg.default_route_active = true;
    cfg.default_route = 0xC0A82B01u;
    cfg.dns_active = false;
    cfg.dns_value = 0u;

    prf::net::Ipv4NetifConfig netif_cfg{};
    REQUIRE(npr::rf::detail::build_netif_config_from_runtime_snapshot(cfg, &netif_cfg));
    CHECK(netif_cfg.valid);
    CHECK(netif_cfg.revision == 42u);
    CHECK(netif_cfg.ip_start == 0xC0A82B20u);
    CHECK(netif_cfg.subnet_mask == 0xFFFFFF00u);
    CHECK(netif_cfg.default_route_active);
    CHECK(netif_cfg.default_route == 0xC0A82B01u);
    CHECK_FALSE(netif_cfg.dns_active);
    CHECK(netif_cfg.modem_ip == 0xC0A82B1Fu);
}

TEST_CASE("network_bridge.clear_netif_config_resets_output") {
    prf::net::Ipv4NetifConfig netif_cfg{};
    netif_cfg.valid = true;
    netif_cfg.ip_start = 1u;
    REQUIRE(npr::rf::detail::clear_netif_config(&netif_cfg));
    CHECK_FALSE(netif_cfg.valid);
}
