#include "net/parp/resolver.hpp"

#include "logger/logger.hpp"
#include "net/parp/policy.hpp"

namespace prf::net::parp {

const char* describe_parp_route_policy_invalid_reason(const ParpRoutePolicyInvalidReason reason) {
    switch (reason) {
        case ParpRoutePolicyInvalidReason::None:
            return "none";
        case ParpRoutePolicyInvalidReason::ConfigParseFailed:
            return "config parse failed";
        case ParpRoutePolicyInvalidReason::StructuralConfigInvalid:
            return "structural config invalid";
        case ParpRoutePolicyInvalidReason::PoolManagerMissing:
            return "pool manager missing";
        case ParpRoutePolicyInvalidReason::PoolSnapshotUnavailable:
            return "pool snapshot unavailable";
        case ParpRoutePolicyInvalidReason::RuleCapacityExceeded:
            return "rule capacity exceeded";
        case ParpRoutePolicyInvalidReason::NetifNameEncodingFailed:
            return "netif name encoding failed";
    }
    return "unknown";
}

namespace {

constexpr uint32_t kLoopbackPrefix = 0x7F000000u;
constexpr uint32_t kLoopbackMask = 0xFF000000u;

bool is_loopback(const uint32_t ip) {
    return (ip & kLoopbackMask) == kLoopbackPrefix;
}

bool is_routable_unicast(const uint32_t ip) {
    return parp_target_ip_is_unicast(ip) && !is_loopback(ip);
}

bool is_eligible_rule(const ParpRouteRule& rule) {
    if (!rule.enabled || !rule.valid || !rule.pool_snapshot.valid) {
        return false;
    }
    if (rule.mode != ParpMode::Proxy || rule.match != ParpMatch::OutOfRange) {
        return false;
    }
    if (rule.ingress_interface.len == 0u || rule.target_interface.len == 0u) {
        return false;
    }
    return true;
}

std::string_view selected_output_name(const ParpRouteRule& rule, const ParpResolvedRule resolved_rule) {
    if (resolved_rule == ParpResolvedRule::R1) {
        return decode_netif_name(rule.ingress_interface);
    }
    return decode_netif_name(rule.target_interface);
}

ParpRouteDecision resolve_single_rule(const ParpRouteRule& rule, const uint32_t src, const uint32_t dst, const size_t rule_index) {
    ParpRouteDecision out{};
    if (match_r1(rule, src, dst)) {
        out.matched = true;
        out.matched_rule_index = rule_index;
        out.rule = ParpResolvedRule::R1;
        return out;
    }
    if (match_r2(rule, src, dst)) {
        out.matched = true;
        out.matched_rule_index = rule_index;
        out.rule = ParpResolvedRule::R2;
        return out;
    }
    if (match_r3(rule, src, dst)) {
        out.matched = true;
        out.matched_rule_index = rule_index;
        out.rule = ParpResolvedRule::R3;
        return out;
    }
    return out;
}

}  // namespace

bool encode_netif_name(const std::string_view name, NetifName* const out) {
    if (out == nullptr || name.empty() || name.size() > out->bytes.size()) {
        return false;
    }
    *out = NetifName{};
    out->len = static_cast<uint8_t>(name.size());
    for (size_t i = 0; i < name.size(); ++i) {
        out->bytes[i] = name[i];
    }
    return true;
}

std::string_view decode_netif_name(const NetifName& name) {
    if (name.len == 0u || name.len > name.bytes.size()) {
        return {};
    }
    return std::string_view(name.bytes.data(), name.len);
}

bool match_r1(const ParpRouteRule& rule, const uint32_t /*src*/, const uint32_t dst) {
    if (!is_eligible_rule(rule) || !is_routable_unicast(dst)) {
        return false;
    }
    return pool::classify_ip_against_pool(rule.pool_snapshot, dst) == pool::PoolIpClass::InRange;
}

bool match_r2(const ParpRouteRule& rule, const uint32_t src, const uint32_t dst) {
    if (!is_eligible_rule(rule) || !is_routable_unicast(src) || !is_routable_unicast(dst)) {
        return false;
    }
    const pool::PoolIpClass src_class = pool::classify_ip_against_pool(rule.pool_snapshot, src);
    const pool::PoolIpClass dst_class = pool::classify_ip_against_pool(rule.pool_snapshot, dst);
    return src_class == pool::PoolIpClass::InRange && dst_class == pool::PoolIpClass::InSubnetOutOfRange;
}

bool match_r3(const ParpRouteRule& rule, const uint32_t src, const uint32_t dst) {
    if (!is_eligible_rule(rule) || !is_routable_unicast(src) || !is_routable_unicast(dst)) {
        return false;
    }
    const pool::PoolIpClass src_class = pool::classify_ip_against_pool(rule.pool_snapshot, src);
    const pool::PoolIpClass dst_class = pool::classify_ip_against_pool(rule.pool_snapshot, dst);
    return src_class != pool::PoolIpClass::InRange && dst_class == pool::PoolIpClass::InSubnetOutOfRange;
}

ParpRouteDecision resolve_parp_route(const std::span<const ParpRouteRule> rules, const uint32_t src, const uint32_t dst) {
    if (!is_routable_unicast(src) || !is_routable_unicast(dst)) {
        return ParpRouteDecision{};
    }

    ParpRouteDecision aggregate{};
    bool have_decision = false;
    for (size_t i = 0; i < rules.size(); ++i) {
        const ParpRouteRule& rule = rules[i];
        if (!is_eligible_rule(rule)) {
            continue;
        }
        const ParpRouteDecision decision = resolve_single_rule(rule, src, dst, i);
        if (!decision.matched) {
            continue;
        }
        if (!have_decision) {
            aggregate = decision;
            have_decision = true;
            continue;
        }
        const ParpRouteRule& lhs = rules[aggregate.matched_rule_index];
        const ParpRouteRule& rhs = rules[decision.matched_rule_index];
        const bool same_out = selected_output_name(lhs, aggregate.rule) == selected_output_name(rhs, decision.rule);
        if (same_out) {
            continue;
        }
        PRF_LOG_ERROR("parp.route: conflict src=%lu dst=%lu", static_cast<unsigned long>(src), static_cast<unsigned long>(dst));
        ParpRouteDecision conflict{};
        conflict.rule = ParpResolvedRule::Conflict;
        return conflict;
    }
    return have_decision ? aggregate : ParpRouteDecision{};
}

}  // namespace prf::net::parp
