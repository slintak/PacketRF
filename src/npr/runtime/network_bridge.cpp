#include "npr/runtime/network_bridge.hpp"
#include "npr/protocol.hpp"

namespace npr::rf {

NprNetworkBridge::NprNetworkBridge(NprRuntime& runtime) : runtime_(runtime) {}

void NprNetworkBridge::set_npr_config(const npr::cfg::NprConfigSection* const /*npr_config*/) {}

namespace detail {

bool build_netif_config_from_runtime_snapshot(const NprNetworkConfig& cfg, prf::net::Ipv4NetifConfig* const netif_cfg) {
    if (netif_cfg == nullptr) {
        return false;
    }
    netif_cfg->valid = true;
    netif_cfg->revision = cfg.revision;
    // lwIP interface IP must be the local NPR-assigned address (`ip_start`).
    // `modem_ip` is master/peer endpoint carried in signaling and can differ
    // on slave role.
    netif_cfg->ip_start = cfg.ip_start;
    netif_cfg->subnet_mask = cfg.subnet_mask;
    netif_cfg->default_route = cfg.default_route;
    netif_cfg->default_route_active = cfg.default_route_active;
    netif_cfg->dns_value = cfg.dns_value;
    netif_cfg->dns_active = cfg.dns_active;
    netif_cfg->modem_ip = cfg.modem_ip;
    return true;
}

bool clear_netif_config(prf::net::Ipv4NetifConfig* const netif_cfg) {
    if (netif_cfg == nullptr) {
        return false;
    }
    *netif_cfg = prf::net::Ipv4NetifConfig{};
    return true;
}

}  // namespace detail

bool NprNetworkBridge::snapshot_primary_ipv4_config(prf::net::Ipv4NetifConfig* const netif_cfg) {
    if (netif_cfg == nullptr) {
        return false;
    }

    NprNetworkConfig cfg{};
    const bool valid = runtime_.network_config_snapshot(&cfg);
    if (!valid) {
        return detail::clear_netif_config(netif_cfg);
    }
    return detail::build_netif_config_from_runtime_snapshot(cfg, netif_cfg);
}

size_t NprNetworkBridge::mtu_bytes() const {
    return npr::protocol::segmenter::kIpv4MtuBytes;
}

bool NprNetworkBridge::enqueue_uplink_ipv4(const uint8_t* const packet, const size_t packet_size) {
    return runtime_.enqueue_ipv4_uplink(packet, packet_size);
}

bool NprNetworkBridge::dequeue_downlink_ipv4(uint8_t* const out, const size_t out_capacity, size_t* const out_size) {
    return runtime_.dequeue_ipv4_downlink(out, out_capacity, out_size);
}

}  // namespace npr::rf
