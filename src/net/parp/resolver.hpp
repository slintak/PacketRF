#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "net/parp/config.hpp"
#include "net/pool/pool_types.hpp"

namespace prf::net::parp {

/// Maximum number of active PARP route rules in one published policy snapshot.
constexpr size_t kMaxParpRouteRules = 8u;

/// Fixed-size network interface name used in PARP route policy snapshots.
struct NetifName final {
    std::array<char, 16> bytes{};
    uint8_t len = 0u;
};

/// Encodes interface name into fixed-size form.
bool encode_netif_name(std::string_view name, NetifName* out);
/// Returns decoded view for fixed-size interface name.
std::string_view decode_netif_name(const NetifName& name);

/// One PARP-derived route rule bound to one ingress interface.
struct ParpRouteRule final {
    NetifName ingress_interface{};
    NetifName target_interface{};
    ParpMode mode = ParpMode::Standard;
    ParpMatch match = ParpMatch::InRange;
    bool enabled = false;
    bool valid = false;
    pool::PoolSnapshot pool_snapshot{};
};

/// Rule id selected by the route resolver.
enum class ParpResolvedRule : uint8_t {
    None = 0u,
    R1,
    R2,
    R3,
    Conflict,
};

/// Reason why one route policy snapshot is invalid and must fail closed.
enum class ParpRoutePolicyInvalidReason : uint8_t {
    None = 0u,
    ConfigParseFailed,
    StructuralConfigInvalid,
    PoolManagerMissing,
    PoolSnapshotUnavailable,
    RuleCapacityExceeded,
    NetifNameEncodingFailed,
};

/// Returns human-readable description for invalid route policy reason.
const char* describe_parp_route_policy_invalid_reason(ParpRoutePolicyInvalidReason reason);

/// Route lookup result for source+destination PARP policy.
struct ParpRouteDecision final {
    bool matched = false;
    size_t matched_rule_index = 0u;
    ParpResolvedRule rule = ParpResolvedRule::None;
};

/// Immutable PARP route policy snapshot published to lwIP hook.
struct ParpRoutePolicySnapshot final {
    enum class State : uint8_t {
        Empty = 0u,
        Ready,
        Invalid,
    };

    State state = State::Empty;
    std::array<ParpRouteRule, kMaxParpRouteRules> rules{};
    size_t rule_count = 0u;
    ParpRoutePolicyInvalidReason invalid_reason = ParpRoutePolicyInvalidReason::None;
};

/// Per-instance rule match helpers used by resolver and tests.
bool match_r1(const ParpRouteRule& rule, uint32_t src, uint32_t dst);
bool match_r2(const ParpRouteRule& rule, uint32_t src, uint32_t dst);
bool match_r3(const ParpRouteRule& rule, uint32_t src, uint32_t dst);

/// Resolves source+destination IPv4 pair against PARP routing policy.
ParpRouteDecision resolve_parp_route(std::span<const ParpRouteRule> rules, uint32_t src, uint32_t dst);

}  // namespace prf::net::parp
