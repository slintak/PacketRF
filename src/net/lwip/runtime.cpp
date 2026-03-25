#include "net/lwip/runtime.hpp"

#include <array>
#include <atomic>

#include "FreeRTOS.h"
#include "logger/logger.hpp"
#include "pico/async_context_freertos.h"
#include "pico/lwip_freertos.h"

extern "C" {
#include "lwip/dns.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/snmp.h"
#include "lwip/stats.h"
#include "lwip/tcpip.h"
}

namespace {

constexpr size_t kMaxLoggedNetifs = 8;
constexpr size_t kMaxIpv4PacketBytes = 1500u;
constexpr uint16_t kDefaultNetifMtu = 1500u;
constexpr size_t kManagedNetifCount = 1u;

enum class ManagedNetifSlot : uint8_t {
    Npr = 0u,
};

struct ManagedNetifState {
    netif iface{};
    bool created = false;
    bool ready = false;
    char name0 = '?';
    char name1 = '?';
    uint8_t num = 0u;
};

struct LwipRuntimeState {
    async_context_freertos_t async_context{};
    std::atomic_bool ready{false};
    std::atomic_uint32_t probe_callbacks{0};
    uint32_t cfg_revision = 0;
    uint16_t netif_mtu = kDefaultNetifMtu;
    size_t max_packet_bytes = kDefaultNetifMtu;
    prf::net::Ipv4LinkAdapter* ipv4_link_adapter = nullptr;
    std::array<uint8_t, kMaxIpv4PacketBytes> uplink_scratch{};
    std::array<ManagedNetifState, kManagedNetifCount> managed_netifs{{
        ManagedNetifState{.iface = {}, .created = false, .ready = false, .name0 = 'n', .name1 = 'p', .num = 2u},
    }};
    bool initialized = false;
};

#if PRF_LOG_INFO_ENABLED
struct NetifSnapshot {
    char ifname[8];
    char ip[IP4ADDR_STRLEN_MAX];
    bool up = false;
    bool link = false;
    uint32_t rx_octets = 0;
    uint32_t tx_octets = 0;
};
#endif

void lwip_probe_cb(void* arg) {
    auto* counter = static_cast<std::atomic_uint32_t*>(arg);
    counter->fetch_add(1);
}

void ip4_from_u32_be(const uint32_t raw, ip4_addr_t* const out) {
    if (out == nullptr) {
        return;
    }
    IP4_ADDR(
        out,
        static_cast<uint8_t>((raw >> 24) & 0xFFu),
        static_cast<uint8_t>((raw >> 16) & 0xFFu),
        static_cast<uint8_t>((raw >> 8) & 0xFFu),
        static_cast<uint8_t>(raw & 0xFFu)
    );
}

ManagedNetifState& managed_netif(LwipRuntimeState& runtime, const ManagedNetifSlot slot) {
    return runtime.managed_netifs[static_cast<size_t>(slot)];
}

err_t managed_netif_output(struct netif* iface, struct pbuf* p, const ip4_addr_t* /*dst*/) {
    if (iface == nullptr || p == nullptr || p->tot_len == 0u) {
        return ERR_VAL;
    }
    auto* runtime = static_cast<LwipRuntimeState*>(iface->state);
    if (runtime == nullptr || runtime->ipv4_link_adapter == nullptr) {
        return ERR_IF;
    }
    if (p->tot_len > runtime->max_packet_bytes || runtime->max_packet_bytes > runtime->uplink_scratch.size()) {
        return ERR_VAL;
    }
    if (pbuf_copy_partial(p, runtime->uplink_scratch.data(), p->tot_len, 0) != p->tot_len) {
        MIB2_STATS_NETIF_INC(iface, ifoutdiscards);
        return ERR_BUF;
    }
    if (!runtime->ipv4_link_adapter->enqueue_uplink_ipv4(runtime->uplink_scratch.data(), p->tot_len)) {
        MIB2_STATS_NETIF_INC(iface, ifoutdiscards);
        return ERR_IF;
    }
    MIB2_STATS_NETIF_ADD(iface, ifoutoctets, p->tot_len);
    MIB2_STATS_NETIF_INC(iface, ifoutucastpkts);
    return ERR_OK;
}

err_t managed_netif_init_fn(struct netif* netif) {
    if (netif == nullptr) {
        return ERR_ARG;
    }
    auto* runtime = static_cast<LwipRuntimeState*>(netif->state);
    if (runtime == nullptr) {
        return ERR_ARG;
    }
    const auto& state = managed_netif(*runtime, ManagedNetifSlot::Npr);
    netif->name[0] = state.name0;
    netif->name[1] = state.name1;
    netif->num = state.num;
    netif->output = managed_netif_output;
    netif->mtu = (runtime != nullptr) ? runtime->netif_mtu : kDefaultNetifMtu;
    netif->flags = NETIF_FLAG_BROADCAST;
    NETIF_SET_CHECKSUM_CTRL(netif, NETIF_CHECKSUM_ENABLE_ALL);
    return ERR_OK;
}

#if PRF_LOG_INFO_ENABLED
size_t collect_netif_snapshots(NetifSnapshot* out, const size_t max_count) {
    if (out == nullptr || max_count == 0) {
        return 0;
    }

    size_t count = 0;
    LOCK_TCPIP_CORE();
    struct netif* iface = nullptr;
    NETIF_FOREACH(iface) {
        if (count >= max_count) {
            break;
        }
        auto& snapshot = out[count++];
        snprintf(snapshot.ifname, sizeof(snapshot.ifname), "%c%c%u", iface->name[0], iface->name[1], iface->num);
        (void)ip4addr_ntoa_r(netif_ip4_addr(iface), snapshot.ip, sizeof(snapshot.ip));
        snapshot.up = netif_is_up(iface) != 0u;
        snapshot.link = netif_is_link_up(iface) != 0u;
#if MIB2_STATS
        snapshot.rx_octets = iface->mib2_counters.ifinoctets;
        snapshot.tx_octets = iface->mib2_counters.ifoutoctets;
#else
        snapshot.rx_octets = 0;
        snapshot.tx_octets = 0;
#endif
    }
    UNLOCK_TCPIP_CORE();

    return count;
}
#endif

bool has_ready_ipv4_netif() {
    bool ready = false;
    LOCK_TCPIP_CORE();
    struct netif* iface = nullptr;
    NETIF_FOREACH(iface) {
        if (netif_is_up(iface) == 0u || netif_is_link_up(iface) == 0u) {
            continue;
        }
        const ip4_addr_t* ip = netif_ip4_addr(iface);
        if (ip != nullptr && !ip4_addr_isany_val(*ip)) {
            ready = true;
            break;
        }
    }
    UNLOCK_TCPIP_CORE();
    return ready;
}

bool ensure_managed_netif_created(LwipRuntimeState& runtime, const ManagedNetifSlot slot) {
    auto& state = managed_netif(runtime, slot);
    if (state.created) {
        return true;
    }
    ip4_addr_t ip{};
    ip4_addr_t mask{};
    ip4_addr_t gw{};
    if (netif_add(
            &state.iface,
            &ip,
            &mask,
            &gw,
            &runtime,
            managed_netif_init_fn,
            tcpip_input
        ) == nullptr) {
        return false;
    }
    state.created = true;
    state.ready = false;
    return true;
}

#if PRF_LOG_INFO_ENABLED
bool any_managed_netif_ready(const LwipRuntimeState& runtime) {
    for (const auto& state : runtime.managed_netifs) {
        if (state.ready) {
            return true;
        }
    }
    return false;
}
#endif

bool apply_managed_netif_config(
    LwipRuntimeState& runtime,
    const ManagedNetifSlot slot,
    const prf::net::Ipv4NetifConfig& cfg
) {
    auto& state = managed_netif(runtime, slot);
    if (!ensure_managed_netif_created(runtime, slot)) {
        return false;
    }

    if (!cfg.valid) {
        netif_set_down(&state.iface);
        netif_set_link_down(&state.iface);
        state.ready = false;
        return true;
    }

    ip4_addr_t ip{};
    ip4_addr_t mask{};
    ip4_addr_t gw{};
    ip4_addr_t dns{};
    ip4_from_u32_be(cfg.ip_start, &ip);
    ip4_from_u32_be(cfg.subnet_mask, &mask);
    const uint32_t gw_raw =
        (cfg.default_route_active && cfg.default_route != 0u && cfg.default_route != 0xFFFFFFFFu)
            ? cfg.default_route
            : cfg.modem_ip;
    ip4_from_u32_be(gw_raw, &gw);
    ip4_from_u32_be(cfg.dns_value, &dns);

    netif_set_addr(&state.iface, &ip, &mask, &gw);
    netif_set_link_up(&state.iface);
    netif_set_up(&state.iface);
    if (cfg.set_as_default_route) {
        netif_set_default(&state.iface);
    }
    if (cfg.dns_active) {
        dns_setserver(0, &dns);
    }
    state.ready = true;
    return true;
}

}  // namespace

namespace prf::net {

struct LwipRuntime::State {
    LwipRuntimeState runtime{};
};

LwipRuntime& LwipRuntime::instance() {
    static LwipRuntime instance;
    return instance;
}

void LwipRuntime::set_ipv4_link_adapter(Ipv4LinkAdapter* const adapter) {
    if (state_ == nullptr) {
        static State state;
        state_ = &state;
    }
    auto& runtime = state_->runtime;
    runtime.ipv4_link_adapter = adapter;
    if (adapter != nullptr) {
        const size_t mtu = adapter->mtu_bytes();
        if (mtu > 0u && mtu <= kMaxIpv4PacketBytes) {
            runtime.max_packet_bytes = mtu;
            runtime.netif_mtu = static_cast<uint16_t>(mtu);
        }
    }
}

bool LwipRuntime::init() {
    if (state_ == nullptr) {
        static State state;
        state_ = &state;
    }
    auto& runtime = state_->runtime;
    if (runtime.initialized) {
        return true;
    }

    async_context_freertos_config_t context_config = async_context_freertos_default_config();
    context_config.task_priority = tskIDLE_PRIORITY + 3;
    context_config.task_stack_size = 2048;
    PRF_LOG_INFO("lwip runtime init begin");
    if (!async_context_freertos_init(&runtime.async_context, &context_config)) {
        PRF_LOG_ERROR("lwip runtime init failed: async context");
        return false;
    }

    if (!lwip_freertos_init(&runtime.async_context.core)) {
        PRF_LOG_ERROR("lwip runtime init failed: lwip_freertos_init");
        return false;
    }

    const err_t probe_rc = tcpip_callback(lwip_probe_cb, &runtime.probe_callbacks);
    if (probe_rc != ERR_OK) {
        PRF_LOG_WARNING("lwip runtime: tcpip_callback failed rc=%d", static_cast<int>(probe_rc));
    }

    runtime.ready.store(true);
    runtime.initialized = true;
    PRF_LOG_INFO("lwip runtime init done");
    return true;
}

bool LwipRuntime::ready() const {
    return (state_ != nullptr) && state_->runtime.ready.load();
}

bool LwipRuntime::ipv4_ready() const {
    if (!ready()) {
        return false;
    }
    return has_ready_ipv4_netif();
}

bool LwipRuntime::netif_ready() const {
    if (state_ == nullptr) {
        return false;
    }
    return managed_netif(state_->runtime, ManagedNetifSlot::Npr).ready;
}

bool LwipRuntime::apply_netif_config(const Ipv4NetifConfig& cfg) {
    if (!ready()) {
        return false;
    }
    auto& runtime = state_->runtime;

    LOCK_TCPIP_CORE();
    if (!apply_managed_netif_config(runtime, ManagedNetifSlot::Npr, cfg)) {
        UNLOCK_TCPIP_CORE();
        PRF_LOG_WARNING("lwip netif: netif_add failed");
        return false;
    }
    runtime.cfg_revision = cfg.revision;
    UNLOCK_TCPIP_CORE();
    return true;
}

bool LwipRuntime::inject_ipv4_packet(const uint8_t* const packet, const size_t packet_size) {
    if (!ready() || packet == nullptr || packet_size == 0u || packet_size > kMaxIpv4PacketBytes) {
        return false;
    }
    auto& runtime = state_->runtime;
    auto& ingress = managed_netif(runtime, ManagedNetifSlot::Npr);
    if (!ingress.ready) {
        return false;
    }

    // Reserve link-layer headroom so routed packets can be forwarded from the
    // NPR ingress netif to Ethernet-like service netifs (us0/ethX) without
    // reallocation failures in etharp_output().
    struct pbuf* p = pbuf_alloc(PBUF_LINK, static_cast<u16_t>(packet_size), PBUF_POOL);
    if (p == nullptr) {
        MIB2_STATS_NETIF_INC(&ingress.iface, ifindiscards);
        return false;
    }
    if (pbuf_take(p, packet, static_cast<u16_t>(packet_size)) != ERR_OK) {
        MIB2_STATS_NETIF_INC(&ingress.iface, ifindiscards);
        pbuf_free(p);
        return false;
    }
    if (ingress.iface.input == nullptr) {
        MIB2_STATS_NETIF_INC(&ingress.iface, ifindiscards);
        pbuf_free(p);
        return false;
    }
    LOCK_TCPIP_CORE();
    const err_t rc = ingress.iface.input(p, &ingress.iface);
    UNLOCK_TCPIP_CORE();
    if (rc != ERR_OK) {
        MIB2_STATS_NETIF_INC(&ingress.iface, ifindiscards);
        pbuf_free(p);
        return false;
    }
    MIB2_STATS_NETIF_ADD(&ingress.iface, ifinoctets, packet_size);
    MIB2_STATS_NETIF_INC(&ingress.iface, ifinucastpkts);
    return true;
}

bool LwipRuntime::memory_stats(LwipHeapStats* const out) const {
    if (out == nullptr) {
        return false;
    }
    *out = {};
#if LWIP_STATS
    out->available = true;
    out->free_bytes = static_cast<uint32_t>(lwip_stats.mem.avail);
    out->used_bytes = static_cast<uint32_t>(lwip_stats.mem.used);
    out->total_bytes = static_cast<uint32_t>(lwip_stats.mem.avail + lwip_stats.mem.used);
    out->peak_used_bytes = static_cast<uint32_t>(lwip_stats.mem.max);
    out->alloc_error_count = static_cast<uint32_t>(lwip_stats.mem.err);
    return true;
#else
    return false;
#endif
}

void LwipRuntime::log_status() const {
#if PRF_LOG_INFO_ENABLED
    const uint32_t probe_callbacks = (state_ != nullptr) ? state_->runtime.probe_callbacks.load() : 0u;
    const uint32_t cfg_rev = (state_ != nullptr) ? state_->runtime.cfg_revision : 0u;
    const int any_netif_ready = (state_ != nullptr && any_managed_netif_ready(state_->runtime)) ? 1 : 0;
    PRF_LOG_INFO(
        "lwip runtime status: ready=%d netif=%d cfg_rev=%lu probe_callbacks=%lu",
        ready() ? 1 : 0,
        any_netif_ready,
        static_cast<unsigned long>(cfg_rev),
        static_cast<unsigned long>(probe_callbacks)
    );
#endif
}

void LwipRuntime::log_counters() const {
#if PRF_LOG_INFO_ENABLED
#if LWIP_STATS
    PRF_LOG_INFO(
        "lwip mem: avail=%lu used=%lu max=%lu err=%u",
        static_cast<unsigned long>(lwip_stats.mem.avail),
        static_cast<unsigned long>(lwip_stats.mem.used),
        static_cast<unsigned long>(lwip_stats.mem.max),
        static_cast<unsigned>(lwip_stats.mem.err)
    );
    PRF_LOG_INFO(
        "lwip proto: link rx=%u tx=%u drop=%u err=%u | ip rx=%u tx=%u drop=%u err=%u",
        static_cast<unsigned>(lwip_stats.link.recv),
        static_cast<unsigned>(lwip_stats.link.xmit),
        static_cast<unsigned>(lwip_stats.link.drop),
        static_cast<unsigned>(lwip_stats.link.err),
        static_cast<unsigned>(lwip_stats.ip.recv),
        static_cast<unsigned>(lwip_stats.ip.xmit),
        static_cast<unsigned>(lwip_stats.ip.drop),
        static_cast<unsigned>(lwip_stats.ip.err)
    );
    PRF_LOG_INFO(
        "lwip proto: udp rx=%u tx=%u | tcp rx=%u tx=%u",
        static_cast<unsigned>(lwip_stats.udp.recv),
        static_cast<unsigned>(lwip_stats.udp.xmit),
        static_cast<unsigned>(lwip_stats.tcp.recv),
        static_cast<unsigned>(lwip_stats.tcp.xmit)
    );
#endif

    NetifSnapshot snapshots[kMaxLoggedNetifs]{};
    const size_t netif_count = collect_netif_snapshots(snapshots, kMaxLoggedNetifs);
    if (netif_count == 0) {
        PRF_LOG_INFO("lwip netif: no interfaces");
        return;
    }

    for (size_t i = 0; i < netif_count; ++i) {
        const auto& snapshot = snapshots[i];
        PRF_LOG_INFO(
            "lwip netif %s ip=%s up=%d link=%d rx=%luKiB tx=%luKiB",
            snapshot.ifname,
            snapshot.ip,
            snapshot.up ? 1 : 0,
            snapshot.link ? 1 : 0,
            static_cast<unsigned long>(snapshot.rx_octets / 1024u),
            static_cast<unsigned long>(snapshot.tx_octets / 1024u)
        );
    }
#endif
}

}  // namespace prf::net
