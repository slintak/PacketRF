#include "net/network_task_runner_logic.hpp"

namespace prf::net::detail {

namespace {

bool same_netif_config(const Ipv4NetifConfig& lhs, const Ipv4NetifConfig& rhs) {
    return lhs.valid == rhs.valid && lhs.revision == rhs.revision && lhs.ip_start == rhs.ip_start &&
           lhs.subnet_mask == rhs.subnet_mask && lhs.default_route == rhs.default_route &&
           lhs.default_route_active == rhs.default_route_active && lhs.dns_value == rhs.dns_value &&
           lhs.dns_active == rhs.dns_active && lhs.modem_ip == rhs.modem_ip &&
           lhs.set_as_default_route == rhs.set_as_default_route;
}

}  // namespace

Ipv4NetifConfig select_runtime_config(
    const std::string_view iface_name,
    const std::span<const EthernetLikeConfigSnapshot> eth_like_cfgs,
    const size_t eth_like_cfg_count
) {
    if (iface_name.empty()) {
        return Ipv4NetifConfig{};
    }
    const size_t capped_count = (eth_like_cfg_count < eth_like_cfgs.size()) ? eth_like_cfg_count : eth_like_cfgs.size();
    for (size_t i = 0; i < capped_count; ++i) {
        if (eth_like_cfgs[i].iface_name == nullptr) {
            continue;
        }
        if (std::string_view(eth_like_cfgs[i].iface_name) == iface_name) {
            return eth_like_cfgs[i].config;
        }
    }
    return Ipv4NetifConfig{};
}

bool should_apply_runtime_config(
    const bool last_cfg_initialized,
    const Ipv4NetifConfig& last_cfg,
    const Ipv4NetifConfig& next_cfg
) {
    return !last_cfg_initialized || !same_netif_config(last_cfg, next_cfg);
}

}  // namespace prf::net::detail
