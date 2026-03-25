#pragma once

#include "lwip/ip4_addr.h"
#include "lwip/netif.h"

#ifdef __cplusplus
extern "C" {
#endif

/// lwIP IPv4 route hook backed by PARP route resolver.
struct netif* parp_route_hook(const ip4_addr_t* src, const ip4_addr_t* dst);

/// Optional route decision trace hook called from lwIP route selection path.
/// Enabled only when `NET_LWIP_ROUTING_LOGS=1`.
void parp_route_result_hook(const ip4_addr_t* src, const ip4_addr_t* dst, const struct netif* selected, int via_policy_hook);

/// Optional forwarding-drop trace hook called from lwIP forwarding path.
/// Enabled only when `NET_LWIP_ROUTING_LOGS=1`.
void parp_forward_drop_hook(
    const ip4_addr_t* src,
    const ip4_addr_t* dst,
    const struct netif* inp,
    const struct netif* out,
    const char* reason
);

/// Optional forwarding output override hook called from lwIP forwarding path.
struct netif* parp_forward_out_hook(const ip4_addr_t* src, const ip4_addr_t* dst, const struct netif* inp, struct netif* selected);

#ifdef __cplusplus
}
#endif
