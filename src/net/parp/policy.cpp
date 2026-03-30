#include "net/parp/policy.hpp"

namespace prf::net::parp {

namespace {

constexpr uint32_t kLimitedBroadcast = 0xFFFFFFFFu;
constexpr uint32_t kMulticastMask = 0xF0000000u;
constexpr uint32_t kMulticastPrefix = 0xE0000000u;

bool is_known_interface(const std::span<const char* const> known_interfaces, const std::string_view iface) {
    if (iface.empty()) {
        return false;
    }
    for (const char* const candidate : known_interfaces) {
        if (candidate == nullptr) {
            continue;
        }
        if (std::string_view(candidate) == iface) {
            return true;
        }
    }
    return false;
}

}  // namespace

bool parp_target_ip_is_unicast(const uint32_t ip) {
    if (ip == 0u || ip == kLimitedBroadcast) {
        return false;
    }
    if ((ip & kMulticastMask) == kMulticastPrefix) {
        return false;
    }
    return true;
}

bool parp_target_ip_guardrail_ok(const uint32_t target_ip, const uint32_t ingress_ip, const pool::PoolSnapshot& pool_snapshot) {
    if (!parp_target_ip_is_unicast(target_ip) || !pool_snapshot.valid || pool_snapshot.subnet_mask == 0u) {
        return false;
    }
    if (ingress_ip != 0u && target_ip == ingress_ip) {
        return false;
    }

    const uint32_t net = pool_snapshot.ip_start & pool_snapshot.subnet_mask;
    const uint32_t bcast = net | (~pool_snapshot.subnet_mask);
    if (target_ip == net || target_ip == bcast) {
        return false;
    }
    return true;
}

ParpDecision match_parp_policy(const ParpMatch match_mode, const pool::PoolIpClass ip_class) {
    if (match_mode == ParpMatch::InRange) {
        return (ip_class == pool::PoolIpClass::InRange) ? ParpDecision::Match : ParpDecision::NoMatch;
    }
    return (ip_class == pool::PoolIpClass::InSubnetOutOfRange) ? ParpDecision::Match : ParpDecision::NoMatch;
}

bool parp_config_is_structurally_valid(
    const ParpConfig& config,
    const std::string_view ingress_interface,
    const std::span<const char* const> known_interfaces
) {
    if (config.mode == ParpMode::Standard) {
        return true;
    }
    if (config.pool.empty() || config.target_interface.empty()) {
        return false;
    }
    if (config.target_interface == ingress_interface) {
        return false;
    }
    return is_known_interface(known_interfaces, config.target_interface);
}

}  // namespace prf::net::parp
