#include "net/eth/netif.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#include "net/parp/runtime.hpp"

extern "C" {
#include "lwip/dns.h"
#include "lwip/etharp.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/snmp.h"
#include "lwip/stats.h"
#include "netif/ethernet.h"
}

namespace {

constexpr size_t kMaxEthFrameBytes = 1600u;

bool emit_tx_frame_bridge(void* const user_ctx, const uint8_t* const frame, const size_t frame_size) {
    auto* const runtime = static_cast<prf::net::eth::EthNetifRuntime*>(user_ctx);
    if (runtime == nullptr) {
        return false;
    }
    return runtime->emit_tx_frame_for_hook(frame, frame_size);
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

void parse_iface_id(const char* const iface_name, char* const out_name0, char* const out_name1, uint8_t* const out_num) {
    if (out_name0 == nullptr || out_name1 == nullptr || out_num == nullptr) {
        return;
    }
    *out_name0 = 'e';
    *out_name1 = 't';
    *out_num = 0u;
    if (iface_name == nullptr) {
        return;
    }
    if (iface_name[0] != '\0') {
        *out_name0 = iface_name[0];
    }
    if (iface_name[1] != '\0') {
        *out_name1 = iface_name[1];
    }
    if (iface_name[2] >= '0' && iface_name[2] <= '9' && iface_name[3] == '\0') {
        *out_num = static_cast<uint8_t>(iface_name[2] - '0');
    }
}

}  // namespace

namespace prf::net::eth {

struct EthNetifRuntime::State {
    netif iface{};
    bool created = false;
    bool ready = false;
    uint32_t applied_ip = 0u;
    uint32_t applied_subnet_mask = 0u;
    uint32_t applied_gateway = 0u;
    bool dns_active = false;
    uint32_t dns_server = 0u;
    uint32_t revision = 0u;
    uint64_t rx_frames = 0u;
    uint64_t tx_frames = 0u;
    uint64_t rx_bytes = 0u;
    uint64_t tx_bytes = 0u;
    std::array<uint8_t, kMaxEthFrameBytes> frame_scratch{};
};

err_t eth_linkoutput(struct netif* const iface, struct pbuf* const p) {
    if (iface == nullptr || p == nullptr || p->tot_len == 0u) {
        return ERR_VAL;
    }
    auto* runtime = static_cast<EthNetifRuntime*>(iface->state);
    if (runtime == nullptr || runtime->state_ == nullptr || runtime->device_ == nullptr) {
        return ERR_IF;
    }
    auto* const state = runtime->state_.get();
    if (p->tot_len > state->frame_scratch.size()) {
        return ERR_BUF;
    }
    if (pbuf_copy_partial(p, state->frame_scratch.data(), p->tot_len, 0) != p->tot_len) {
        LINK_STATS_INC(link.drop);
        MIB2_STATS_NETIF_INC(iface, ifoutdiscards);
        return ERR_BUF;
    }
    if (!runtime->device_->enqueue_tx_frame(state->frame_scratch.data(), p->tot_len)) {
        LINK_STATS_INC(link.drop);
        MIB2_STATS_NETIF_INC(iface, ifoutdiscards);
        return ERR_USE;
    }

    LINK_STATS_INC(link.xmit);
    MIB2_STATS_NETIF_ADD(iface, ifoutoctets, p->tot_len);
    if ((p->flags & PBUF_FLAG_LLBCAST) != 0u || (p->flags & PBUF_FLAG_LLMCAST) != 0u) {
        MIB2_STATS_NETIF_INC(iface, ifoutnucastpkts);
    } else {
        MIB2_STATS_NETIF_INC(iface, ifoutucastpkts);
    }
    state->tx_frames += 1u;
    state->tx_bytes += p->tot_len;
    return ERR_OK;
}

err_t eth_netif_init_fn(struct netif* const iface) {
    if (iface == nullptr) {
        return ERR_ARG;
    }
    auto* runtime = static_cast<EthNetifRuntime*>(iface->state);
    if (runtime == nullptr || runtime->device_ == nullptr) {
        return ERR_ARG;
    }
    iface->name[0] = runtime->iface_name0_;
    iface->name[1] = runtime->iface_name1_;
    iface->num = runtime->iface_num_;
    iface->mtu = lwip_mtu_from_frame_bytes_no_fcs(runtime->device_->mtu_bytes());
    iface->hwaddr_len = 6u;
    std::memcpy(iface->hwaddr, runtime->device_->mac_address(), 6u);
    iface->output = etharp_output;
    iface->linkoutput = eth_linkoutput;
    iface->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET | NETIF_FLAG_IGMP;
    NETIF_SET_CHECKSUM_CTRL(iface, NETIF_CHECKSUM_ENABLE_ALL);
    return ERR_OK;
}

EthNetifRuntime::EthNetifRuntime(const char* const iface_name)
    : iface_name_text_(iface_name != nullptr ? iface_name : "et1"),
      state_(std::make_unique<State>()) {
    parse_iface_id(iface_name, &iface_name0_, &iface_name1_, &iface_num_);
}

EthNetifRuntime::~EthNetifRuntime() = default;

bool EthNetifRuntime::bind_device(IEthernetDevice* const device) {
    if (state_ != nullptr && state_->created && device_ != nullptr && device != device_) {
        return false;
    }
    device_ = device;
    if (device_ != nullptr && rx_wakeup_task_ != nullptr) {
        device_->set_rx_wakeup_context(rx_wakeup_task_);
    }
    return true;
}

void EthNetifRuntime::set_rx_wakeup_context(const TaskHandle_t task_handle) {
    rx_wakeup_task_ = task_handle;
    if (device_ != nullptr) {
        device_->set_rx_wakeup_context(task_handle);
    }
}

bool EthNetifRuntime::bind_parp_eth_config(
    const cfg::EthConfigSection* const config,
    pool::Ipv4PoolManager* const pool_manager,
    const std::span<const char* const> known_interfaces
) {
    if (config == nullptr || pool_manager == nullptr) {
        return false;
    }
    if (parp_runtime_ == nullptr) {
        parp_runtime_ = std::make_unique<parp::InterfaceParpRuntime>();
    }
    return parp_runtime_->bind_eth_config(iface_name_text_, config, pool_manager, nullptr, known_interfaces);
}

bool EthNetifRuntime::bind_parp_usb_config(
    const cfg::UsbConfigSection* const config,
    pool::Ipv4PoolManager* const pool_manager,
    const std::span<const char* const> known_interfaces
) {
    if (config == nullptr || pool_manager == nullptr) {
        return false;
    }
    if (parp_runtime_ == nullptr) {
        parp_runtime_ = std::make_unique<parp::InterfaceParpRuntime>();
    }
    return parp_runtime_->bind_usb_config(iface_name_text_, config, pool_manager, nullptr, known_interfaces);
}

bool EthNetifRuntime::parp_status_snapshot(parp::ParpStatusSnapshot* const out) const {
    if (out == nullptr) {
        return false;
    }
    if (parp_runtime_ == nullptr) {
        *out = parp::ParpStatusSnapshot{};
        return true;
    }
    return parp_runtime_->status_snapshot(out);
}

bool EthNetifRuntime::init() {
    if (device_ == nullptr || state_ == nullptr) {
        return false;
    }
    if (!device_->init()) {
        return false;
    }
    if (state_->created) {
        return true;
    }

    ip4_addr_t ip{};
    ip4_addr_t mask{};
    ip4_addr_t gw{};
    state_->iface.state = this;
    LOCK_TCPIP_CORE();
    const bool added = netif_add(&state_->iface, &ip, &mask, &gw, this, eth_netif_init_fn, ethernet_input) != nullptr;
    UNLOCK_TCPIP_CORE();
    if (!added) {
        return false;
    }
    state_->created = true;
    return true;
}

bool EthNetifRuntime::apply_config(const Ipv4NetifConfig& config) {
    if (state_ == nullptr || !init()) {
        return false;
    }
    if (!config.valid || config.ip_start == 0u || config.subnet_mask == 0u) {
        LOCK_TCPIP_CORE();
        netif_set_down(&state_->iface);
        netif_set_link_down(&state_->iface);
        UNLOCK_TCPIP_CORE();
        state_->ready = false;
        state_->applied_ip = 0u;
        state_->applied_subnet_mask = 0u;
        state_->applied_gateway = 0u;
        state_->dns_active = false;
        state_->dns_server = 0u;
        state_->revision = config.revision;
        return true;
    }

    ip4_addr_t ip{};
    ip4_addr_t mask{};
    ip4_addr_t gw{};
    ip4_addr_t dns{};
    ip4_from_u32_be(config.ip_start, &ip);
    ip4_from_u32_be(config.subnet_mask, &mask);
    ip4_from_u32_be(config.default_route, &gw);
    ip4_from_u32_be(config.dns_value, &dns);

    LOCK_TCPIP_CORE();
    netif_set_addr(&state_->iface, &ip, &mask, &gw);
    netif_set_up(&state_->iface);
    if (device_->link_up()) {
        netif_set_link_up(&state_->iface);
    } else {
        netif_set_link_down(&state_->iface);
    }
    if (config.dns_active) {
        dns_setserver(0, &dns);
    }
    if (config.set_as_default_route) {
        netif_set_default(&state_->iface);
    }
    UNLOCK_TCPIP_CORE();

    state_->ready = true;
    state_->applied_ip = config.ip_start;
    state_->applied_subnet_mask = config.subnet_mask;
    state_->applied_gateway = config.default_route;
    state_->dns_active = config.dns_active;
    state_->dns_server = config.dns_value;
    state_->revision = config.revision;
    return true;
}

void EthNetifRuntime::service() {
    if (state_ == nullptr || !state_->created || device_ == nullptr) {
        return;
    }
    device_->service();

    LOCK_TCPIP_CORE();
    if (device_->link_up()) {
        netif_set_link_up(&state_->iface);
    } else {
        netif_set_link_down(&state_->iface);
    }
    UNLOCK_TCPIP_CORE();

    size_t frame_size = 0u;
    while (device_->dequeue_rx_frame(state_->frame_scratch.data(), state_->frame_scratch.size(), &frame_size)) {
        if (frame_size == 0u || frame_size > state_->frame_scratch.size()) {
            continue;
        }
        bool consumed_by_hook = false;
        if (parp_runtime_ != nullptr) {
            ArpFrameEvent event{};
            if (parse_arp_frame_event(state_->frame_scratch.data(), frame_size, true, &event) && event.operation == 1u) {
                ArpIngressContext context{};
                context.iface_name = iface_name_text_;
                context.ingress_mac = device_->mac_address();
                context.frame = state_->frame_scratch.data();
                context.frame_size = frame_size;
                context.event = event;
                context.emit_tx_frame = &emit_tx_frame_bridge;
                context.emit_tx_frame_user_ctx = this;
                consumed_by_hook = parp_runtime_->on_arp_request(context) == ArpIngressHandlerResult::Consumed;
            }
        }
        if (consumed_by_hook) {
            continue;
        }

        struct pbuf* const p = pbuf_alloc(PBUF_RAW, frame_size, PBUF_POOL);
        if (p == nullptr) {
            LINK_STATS_INC(link.memerr);
            LINK_STATS_INC(link.drop);
            MIB2_STATS_NETIF_INC(&state_->iface, ifindiscards);
            continue;
        }
        if (pbuf_take(p, state_->frame_scratch.data(), frame_size) != ERR_OK) {
            LINK_STATS_INC(link.memerr);
            LINK_STATS_INC(link.drop);
            MIB2_STATS_NETIF_INC(&state_->iface, ifindiscards);
            pbuf_free(p);
            continue;
        }

        LINK_STATS_INC(link.recv);
        MIB2_STATS_NETIF_ADD(&state_->iface, ifinoctets, frame_size);
        if ((p->flags & PBUF_FLAG_LLBCAST) != 0u || (p->flags & PBUF_FLAG_LLMCAST) != 0u) {
            MIB2_STATS_NETIF_INC(&state_->iface, ifinnucastpkts);
        } else {
            MIB2_STATS_NETIF_INC(&state_->iface, ifinucastpkts);
        }

        LOCK_TCPIP_CORE();
        const err_t input_result = state_->iface.input(p, &state_->iface);
        UNLOCK_TCPIP_CORE();
        if (input_result != ERR_OK) {
            MIB2_STATS_NETIF_INC(&state_->iface, ifindiscards);
            pbuf_free(p);
            continue;
        }
        state_->rx_frames += 1u;
        state_->rx_bytes += frame_size;
    }
}

bool EthNetifRuntime::ready() const {
    return state_ != nullptr && state_->ready;
}

bool EthNetifRuntime::status_snapshot(EthNetifStatusSnapshot* const out) const {
    if (out == nullptr) {
        return false;
    }
    *out = EthNetifStatusSnapshot{};
    if (state_ == nullptr || device_ == nullptr) {
        return true;
    }

    out->initialized = device_->ready() || state_->created;
    out->ready = state_->ready;
    out->link_up = device_->link_up();
    out->netif_up = state_->created && netif_is_up(&state_->iface);
    out->netif_link_up = state_->created && netif_is_link_up(&state_->iface);
    out->ip = state_->applied_ip;
    out->subnet_mask = state_->applied_subnet_mask;
    out->gateway = state_->applied_gateway;
    out->dns_active = state_->dns_active;
    out->dns_server = state_->dns_server;
    out->rx_frames = state_->rx_frames;
    out->tx_frames = state_->tx_frames;
    out->rx_bytes = state_->rx_bytes;
    out->tx_bytes = state_->tx_bytes;
    return true;
}

bool EthNetifRuntime::binding_snapshot(EthNetifBindingSnapshot* const out) const {
    if (out == nullptr) {
        return false;
    }
    *out = EthNetifBindingSnapshot{};
    if (state_ == nullptr || !state_->created) {
        return true;
    }
    out->valid = true;
    out->lwip_netif = const_cast<netif*>(&state_->iface);
    out->ip = state_->applied_ip;
    out->subnet_mask = state_->applied_subnet_mask;
    out->link_up = netif_is_link_up(&state_->iface);
    out->revision = state_->revision;
    return true;
}

bool EthNetifRuntime::emit_tx_frame_for_hook(const uint8_t* const frame, const size_t frame_size) {
    if (device_ == nullptr || frame == nullptr || frame_size == 0u) {
        return false;
    }
    return device_->enqueue_tx_frame(frame, frame_size);
}

}  // namespace prf::net::eth
