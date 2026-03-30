#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "net/parp/config.hpp"
#include "net/pool/pool_types.hpp"

namespace prf::net::parp {

/// Result of PARP destination filtering.
enum class ParpDecision : uint8_t {
    NoMatch = 0u,
    Match,
};

/// Returns true when the IPv4 address is a valid unicast candidate for PARP.
bool parp_target_ip_is_unicast(uint32_t ip);
/// Applies common PARP guardrails to destination IP against ingress subnet.
bool parp_target_ip_guardrail_ok(uint32_t target_ip, uint32_t ingress_ip, const pool::PoolSnapshot& pool_snapshot);
/// Maps pool classification to PARP match result according to current policy.
ParpDecision match_parp_policy(ParpMatch match_mode, pool::PoolIpClass ip_class);
/// Performs static config validation that does not require pool snapshot.
bool parp_config_is_structurally_valid(
    const ParpConfig& config,
    std::string_view ingress_interface,
    std::span<const char* const> known_interfaces
);

}  // namespace prf::net::parp
