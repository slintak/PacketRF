#include "net/lwip/parp_route_hook.hpp"

#include <array>
#include <cstdio>
#include <string_view>

#include "logger/logger.hpp"
#include "net/parp/ipv4_subnet.hpp"

extern "C" {
#include "lwip/def.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "lwip/tcpip.h"
}

namespace {

struct HookPolicy final {
    prf::net::parp::ParpRoutePolicySnapshot::State state = prf::net::parp::ParpRoutePolicySnapshot::State::Empty;
    std::array<prf::net::parp::ParpRouteRule, prf::net::parp::kMaxParpRouteRules> rules{};
    std::array<netif*, prf::net::parp::kMaxParpRouteRules> ingress_out{};
    std::array<netif*, prf::net::parp::kMaxParpRouteRules> target_out{};
    size_t rule_count = 0u;
};

HookPolicy g_policy{};

uint32_t ip4_to_u32_be(const ip4_addr_t* const ip) {
    if (ip == nullptr) {
        return 0u;
    }
    return lwip_ntohl(ip4_addr_get_u32(ip));
}

netif* find_netif_from_name(const prf::net::parp::NetifName& name) {
    const std::string_view view = prf::net::parp::decode_netif_name(name);
    if (view.empty()) {
        return nullptr;
    }
    std::array<char, 17> c_name{};
    for (size_t i = 0; i < view.size() && i < (c_name.size() - 1u); ++i) {
        c_name[i] = view[i];
    }
    c_name[view.size()] = '\0';
    return netif_find(c_name.data());
}

#if NET_LWIP_ROUTING_LOGS
const char* ip4_text(const ip4_addr_t* const ip, char* const out, const size_t out_size) {
    if (out == nullptr || out_size == 0u) {
        return "";
    }
    if (ip == nullptr) {
        out[0] = '\0';
        return "<nil>";
    }
    const char* const text = ip4addr_ntoa_r(ip, out, static_cast<int>(out_size));
    return (text != nullptr) ? text : "<invalid>";
}

const char* netif_text(const netif* const iface, char* const out, const size_t out_size) {
    if (out == nullptr || out_size == 0u) {
        return "";
    }
    if (iface == nullptr) {
        out[0] = '\0';
        return "<none>";
    }
    snprintf(out, out_size, "%c%c%u", iface->name[0], iface->name[1], static_cast<unsigned>(iface->num));
    return out;
}
#endif

bool netif_name_is_prefix(const netif* const iface, const char c0, const char c1) {
    if (iface == nullptr) {
        return false;
    }
    return iface->name[0] == c0 && iface->name[1] == c1;
}

bool dst_in_subnet(const ip4_addr_t* const dst, const netif* const iface) {
    if (dst == nullptr || iface == nullptr) {
        return false;
    }
    if (ip4_addr_isany_val(*netif_ip4_addr(iface)) || ip4_addr_isany_val(*netif_ip4_netmask(iface))) {
        return false;
    }
    return prf::net::parp::ipv4_is_in_subnet(
        ip4_addr_get_u32(dst),
        ip4_addr_get_u32(netif_ip4_addr(iface)),
        ip4_addr_get_u32(netif_ip4_netmask(iface))
    );
}

netif* first_up_netif_by_prefix(const char c0, const char c1, const netif* const exclude) {
    for (netif* it = netif_list; it != nullptr; it = it->next) {
        if (it == exclude) {
            continue;
        }
        if (!netif_name_is_prefix(it, c0, c1)) {
            continue;
        }
        if (!netif_is_up(it) || !netif_is_link_up(it)) {
            continue;
        }
        return it;
    }
    return nullptr;
}

netif* first_up_netif_by_prefix_with_dst_subnet(
    const char c0,
    const char c1,
    const netif* const exclude,
    const ip4_addr_t* const dst
) {
    for (netif* it = netif_list; it != nullptr; it = it->next) {
        if (it == exclude) {
            continue;
        }
        if (!netif_name_is_prefix(it, c0, c1)) {
            continue;
        }
        if (!netif_is_up(it) || !netif_is_link_up(it)) {
            continue;
        }
        if (!dst_in_subnet(dst, it)) {
            continue;
        }
        return it;
    }
    return nullptr;
}

}  // namespace

extern "C" struct netif* parp_route_hook(const ip4_addr_t* const src, const ip4_addr_t* const dst) {
    if (src == nullptr || dst == nullptr) {
        return nullptr;
    }
    if (g_policy.state != prf::net::parp::ParpRoutePolicySnapshot::State::Ready || g_policy.rule_count == 0u) {
        return nullptr;
    }
    const uint32_t src_be = ip4_to_u32_be(src);
    const uint32_t dst_be = ip4_to_u32_be(dst);
    const std::span<const prf::net::parp::ParpRouteRule> rule_span(g_policy.rules.data(), g_policy.rule_count);
    const prf::net::parp::ParpRouteDecision decision = prf::net::parp::resolve_parp_route(rule_span, src_be, dst_be);
    if (!decision.matched || decision.matched_rule_index >= g_policy.rule_count) {
        return nullptr;
    }
    if (decision.rule == prf::net::parp::ParpResolvedRule::R1) {
        return g_policy.ingress_out[decision.matched_rule_index];
    }
    if (decision.rule == prf::net::parp::ParpResolvedRule::R2 || decision.rule == prf::net::parp::ParpResolvedRule::R3) {
        return g_policy.target_out[decision.matched_rule_index];
    }
    return nullptr;
}

extern "C" void parp_route_result_hook(
    const ip4_addr_t* const src,
    const ip4_addr_t* const dst,
    const struct netif* const selected,
    const int via_policy_hook
) {
#if NET_LWIP_ROUTING_LOGS
    char src_buf[16]{};
    char dst_buf[16]{};
    char out_if_buf[8]{};
    PRF_LOG_INFO(
        "lwip.route: src=%s dst=%s out=%s via=%s",
        ip4_text(src, src_buf, sizeof(src_buf)),
        ip4_text(dst, dst_buf, sizeof(dst_buf)),
        netif_text(selected, out_if_buf, sizeof(out_if_buf)),
        (via_policy_hook != 0) ? "policy" : "core"
    );
#else
    (void)src;
    (void)dst;
    (void)selected;
    (void)via_policy_hook;
#endif
}

extern "C" void parp_forward_drop_hook(
    const ip4_addr_t* const src,
    const ip4_addr_t* const dst,
    const struct netif* const inp,
    const struct netif* const out,
    const char* const reason
) {
#if NET_LWIP_ROUTING_LOGS
    char src_buf[16]{};
    char dst_buf[16]{};
    char in_if_buf[8]{};
    char out_if_buf[8]{};
    PRF_LOG_WARNING(
        "lwip.forward.drop: src=%s dst=%s in=%s out=%s reason=%s",
        ip4_text(src, src_buf, sizeof(src_buf)),
        ip4_text(dst, dst_buf, sizeof(dst_buf)),
        netif_text(inp, in_if_buf, sizeof(in_if_buf)),
        netif_text(out, out_if_buf, sizeof(out_if_buf)),
        (reason != nullptr) ? reason : "<none>"
    );
#else
    (void)src;
    (void)dst;
    (void)inp;
    (void)out;
    (void)reason;
#endif
}

extern "C" struct netif* parp_forward_out_hook(
    const ip4_addr_t* const src,
    const ip4_addr_t* const dst,
    const struct netif* const inp,
    struct netif* const selected
) {
    if (inp == nullptr || dst == nullptr) {
        return selected;
    }

    // Keep normal routing unless lwIP selected no route or same ingress netif.
    if (selected != nullptr && selected != inp) {
        return selected;
    }

    netif* override = nullptr;
    if (netif_name_is_prefix(inp, 'n', 'p')) {
        override = first_up_netif_by_prefix_with_dst_subnet('e', 't', inp, dst);
        if (override == nullptr) {
            override = first_up_netif_by_prefix('e', 't', inp);
        }
    } else if (netif_name_is_prefix(inp, 'e', 't')) {
        if (!dst_in_subnet(dst, inp)) {
            override = first_up_netif_by_prefix('n', 'p', inp);
        }
    }

    if (override == nullptr) {
        return selected;
    }

#if NET_LWIP_ROUTING_LOGS
    char src_buf[16]{};
    char dst_buf[16]{};
    char in_if_buf[8]{};
    char selected_buf[8]{};
    char out_if_buf[8]{};
    PRF_LOG_INFO(
        "lwip.forward.override: src=%s dst=%s in=%s selected=%s out=%s",
        ip4_text(src, src_buf, sizeof(src_buf)),
        ip4_text(dst, dst_buf, sizeof(dst_buf)),
        netif_text(inp, in_if_buf, sizeof(in_if_buf)),
        netif_text(selected, selected_buf, sizeof(selected_buf)),
        netif_text(override, out_if_buf, sizeof(out_if_buf))
    );
#else
    (void)src;
#endif
    return override;
}

namespace prf::net::lwip {

void publish_parp_route_policy(const parp::ParpRoutePolicySnapshot& snapshot) {
    LOCK_TCPIP_CORE();
    g_policy = HookPolicy{};
    g_policy.state = snapshot.state;
    if (snapshot.state != parp::ParpRoutePolicySnapshot::State::Ready) {
        UNLOCK_TCPIP_CORE();
        return;
    }
    if (snapshot.rule_count > g_policy.rules.size()) {
        g_policy.state = parp::ParpRoutePolicySnapshot::State::Invalid;
        UNLOCK_TCPIP_CORE();
        return;
    }

    for (size_t i = 0; i < snapshot.rule_count; ++i) {
        g_policy.rules[i] = snapshot.rules[i];
        g_policy.ingress_out[i] = find_netif_from_name(snapshot.rules[i].ingress_interface);
        g_policy.target_out[i] = find_netif_from_name(snapshot.rules[i].target_interface);
        if (g_policy.ingress_out[i] == nullptr || g_policy.target_out[i] == nullptr) {
            g_policy = HookPolicy{};
            g_policy.state = parp::ParpRoutePolicySnapshot::State::Invalid;
            PRF_LOG_ERROR("parp.route: publish failed, missing netif for rule index %lu", static_cast<unsigned long>(i));
            UNLOCK_TCPIP_CORE();
            return;
        }
    }
    g_policy.rule_count = snapshot.rule_count;
    UNLOCK_TCPIP_CORE();
}

void clear_parp_route_policy() {
    LOCK_TCPIP_CORE();
    g_policy = HookPolicy{};
    g_policy.state = parp::ParpRoutePolicySnapshot::State::Invalid;
    UNLOCK_TCPIP_CORE();
}

}  // namespace prf::net::lwip
