#include "npr/runtime/pool_source_sync.hpp"

namespace npr::rf::detail {

void sync_pool_source_snapshot(
    prf::net::pool::IPoolSourceSink* const sink,
    const bool phy_ready,
    const bool snapshot_valid,
    const NprNetworkConfig& network_config,
    PoolSourcePublishState* const state
) {
    if (sink == nullptr || state == nullptr) {
        return;
    }

    if (!phy_ready || !snapshot_valid) {
        if (state->published) {
            (void)sink->clear_source_snapshot("np2");
            state->published = false;
            state->revision = 0u;
        }
        return;
    }

    if (state->published && state->revision == network_config.revision) {
        return;
    }

    prf::net::pool::PoolSourceSnapshot snapshot{};
    snapshot.valid = network_config.valid && network_config.ip_size > 0u;
    snapshot.source_revision = network_config.revision;
    snapshot.ip_start = snapshot.valid ? network_config.ip_start : 0u;
    snapshot.ip_size = snapshot.valid ? network_config.ip_size : 0u;
    snapshot.subnet_mask = network_config.subnet_mask;
    snapshot.gateway_active = network_config.default_route_active;
    snapshot.gateway = network_config.default_route;
    snapshot.dns_active = network_config.dns_active;
    snapshot.dns_server = network_config.dns_value;
    snapshot.interface_ip_valid = network_config.valid;
    snapshot.interface_ip = network_config.modem_ip;
    (void)sink->publish_source_snapshot("np2", snapshot);
    state->published = true;
    state->revision = network_config.revision;
}

}  // namespace npr::rf::detail
