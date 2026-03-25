#pragma once

#include <cstddef>
#include <span>
#include <string_view>

#include "net/network_task_runner.hpp"

namespace prf::net::detail {

/// Returns config snapshot matched by interface name; unmatched name returns empty config.
Ipv4NetifConfig select_runtime_config(
    std::string_view iface_name,
    std::span<const EthernetLikeConfigSnapshot> eth_like_cfgs,
    size_t eth_like_cfg_count
);

/// Returns true when runtime config should be (re)applied to backend.
bool should_apply_runtime_config(
    bool last_cfg_initialized,
    const Ipv4NetifConfig& last_cfg,
    const Ipv4NetifConfig& next_cfg
);

}  // namespace prf::net::detail
