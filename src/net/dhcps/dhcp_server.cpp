/**
 * This file contains code derived from the DHCP server implementation
 * originally developed by Espressif Systems and distributed as part of ESP-IDF.
 *
 * Original source: ESP-IDF DHCP server (dhcpserver.c / dhcpserver.h)
 * Copyright (c) Espressif Systems.
 *
 * Portions of the original implementation have been adapted and modified
 * for use in the PacketRF project.
 *
 * The original code is licensed under the Apache License, Version 2.0.
 * In accordance with the license terms, the portions of this file derived
 * from that implementation are also distributed under the Apache License,
 * Version 2.0.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "net/dhcps/dhcp_server.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>

#include "hal/time.hpp"
#include "logger/logger.hpp"

#if __has_include("lwip/ip_addr.h")
extern "C" {
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/tcpip.h"
#include "lwip/udp.h"
}
#define PRF_NET_DHCP_HAS_LWIP_UDP 1
#else
#define PRF_NET_DHCP_HAS_LWIP_UDP 0
#endif

/// @namespace prf::net::dhcps
///
/// DHCP server implementation used by the PacketRF networking stack.
///
/// This implementation is derived from the DHCP server originally provided
/// in ESP-IDF by Espressif Systems. Parts of the original C implementation
/// (dhcpserver.c / dhcpserver.h) have been adapted and refactored for use
/// in the PacketRF firmware.
///
/// The derived portions of this code are distributed under the Apache License
/// Version 2.0, in accordance with the license of the original implementation.
///
/// This version of the DHCP server is tailored for PacketRF and integrates
/// with:
///
/// - lwIP networking stack
/// - PacketRF IP pool allocation
/// - embedded operation on RP2350
///
/// Compared to the original ESP-IDF implementation, this version focuses on
/// lightweight operation and tight integration with the PacketRF networking
/// architecture.
namespace prf::net::dhcps {

namespace {

constexpr uint8_t kClientMarker = 0xD1u;

uint64_t ms_to_expiry_s(const uint64_t now_ms, const uint64_t expires_at_ms) {
    if (expires_at_ms == std::numeric_limits<uint64_t>::max()) {
        return std::numeric_limits<uint64_t>::max();
    }
    if (expires_at_ms <= now_ms) {
        return 0u;
    }
    return (expires_at_ms - now_ms + 999u) / 1000u;
}

std::string bytes_to_hex(const uint8_t* const bytes, const size_t count) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out{};
    out.reserve(count * 2u);
    for (size_t i = 0; i < count; ++i) {
        out.push_back(kHex[(bytes[i] >> 4) & 0x0Fu]);
        out.push_back(kHex[bytes[i] & 0x0Fu]);
    }
    return out;
}

std::string format_ipv4(const uint32_t ip) {
    char out[20]{};
    std::snprintf(
        out,
        sizeof(out),
        "%u.%u.%u.%u",
        static_cast<unsigned>((ip >> 24) & 0xFFu),
        static_cast<unsigned>((ip >> 16) & 0xFFu),
        static_cast<unsigned>((ip >> 8) & 0xFFu),
        static_cast<unsigned>(ip & 0xFFu)
    );
    return std::string(out);
}

uint64_t fnv1a64(std::span<const uint8_t> bytes) {
    uint64_t hash = 1469598103934665603ull;
    for (const uint8_t byte : bytes) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash;
}

bool in_same_subnet(const uint32_t lhs, const uint32_t rhs, const uint32_t mask) {
    return (lhs & mask) == (rhs & mask);
}

bool ip_in_pool(const pool::PoolSnapshot& snapshot, const uint32_t ip) {
    return snapshot.valid && ip >= snapshot.ip_start && ip < (snapshot.ip_start + snapshot.ip_size);
}

struct BoundIpMatchContext final {
    std::string_view interface_name{};
    uint32_t target_ip = 0u;
    bool match = false;
};

struct ReleaseSearchContext final {
    uint8_t server_index = 0u;
    bool release_committed = false;
    bool found = false;
    pool::PoolClientIdentity client{};
};

bool section_name_server_index(const char* const section_name, uint8_t* const out_index) {
    if (section_name == nullptr || !std::string_view(section_name).starts_with("dhcps") || out_index == nullptr) {
        return false;
    }
    const char suffix = section_name[5];
    if (suffix < '1' || suffix > '9') {
        return false;
    }
    *out_index = static_cast<uint8_t>(suffix - '0');
    return true;
}

#if PRF_NET_DHCP_HAS_LWIP_UDP
void ip4_from_u32_be(const uint32_t raw, ip_addr_t* const out) {
    if (out == nullptr) {
        return;
    }
    IP4_ADDR(
        ip_2_ip4(out),
        static_cast<uint8_t>((raw >> 24) & 0xFFu),
        static_cast<uint8_t>((raw >> 16) & 0xFFu),
        static_cast<uint8_t>((raw >> 8) & 0xFFu),
        static_cast<uint8_t>(raw & 0xFFu)
    );
    IP_SET_TYPE_VAL(*out, IPADDR_TYPE_V4);
}

std::string format_lwip_ifname(const struct netif* const iface) {
    if (iface == nullptr) {
        return std::string("??");
    }
    char out[8]{};
    std::snprintf(out, sizeof(out), "%c%c%u", iface->name[0], iface->name[1], static_cast<unsigned>(iface->num));
    return std::string(out);
}

#endif

bool find_bound_ip_match_visitor(const pool::PoolAllocationEntryView& entry, void* const user_ctx) {
    auto* const ctx = static_cast<BoundIpMatchContext*>(user_ctx);
    if (ctx == nullptr) {
        return false;
    }
    if (entry.allocation.state != pool::PoolAllocationState::Committed || entry.allocation.ip_start != ctx->target_ip) {
        return true;
    }
    pool::PoolClientIdentity expected{};
    ctx->match = pool::make_pool_client_identity(ctx->interface_name, &expected) &&
                 pool::pool_client_identity_equals(expected, entry.client);
    return !ctx->match;
}

bool find_releasable_allocation_visitor(const pool::PoolAllocationEntryView& entry, void* const user_ctx) {
    auto* const ctx = static_cast<ReleaseSearchContext*>(user_ctx);
    if (ctx == nullptr) {
        return false;
    }
    if (entry.client.client_id_len < 3u || entry.client.client_id[0] != kClientMarker || entry.client.client_id[1] != ctx->server_index) {
        return true;
    }
    if (!ctx->release_committed && entry.allocation.state == pool::PoolAllocationState::Committed) {
        return true;
    }
    ctx->client = entry.client;
    ctx->found = true;
    return false;
}

}  // namespace

bool DhcpServerManager::init(
    const std::span<cfg::DhcpServerConfigSection* const> sections,
    pool::Ipv4PoolManager& pool_manager,
    IDhcpInterfaceBindingProvider& interface_provider
) {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (sections.size() > kMaxServers) {
        return false;
    }
    pool_manager_ = &pool_manager;
    interface_provider_ = &interface_provider;
    server_count_ = sections.size();
    for (auto& server : servers_) {
        server = {};
    }
    for (size_t i = 0; i < sections.size(); ++i) {
        if (sections[i] == nullptr || !sections[i]->valid()) {
            return false;
        }
        ServerRuntime& runtime = servers_[i];
        runtime.owner = this;
        runtime.used = true;
        runtime.section = sections[i];
        if (!section_name_server_index(runtime.section->raw_view().section_name(), &runtime.server_index)) {
            return false;
        }
    }
    initialized_ = true;
    return true;
}

void DhcpServerManager::service(const uint64_t now_ms) {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (!initialized_) {
        return;
    }
    for (size_t i = 0; i < server_count_; ++i) {
        refresh_server(servers_[i], now_ms);
    }
}

bool DhcpServerManager::handle_test_packet(const std::string_view server_id, const std::span<const uint8_t> bytes, const uint64_t now_ms) {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    ServerRuntime* const runtime = find_server(server_id);
    if (runtime == nullptr) {
        return false;
    }
    refresh_server(*runtime, now_ms);
    wire::ParsedMessage request{};
    if (!wire::parse_message(bytes, &request) || !request.valid) {
        return false;
    }
    return process_packet(*runtime, request, now_ms);
}

bool DhcpServerManager::take_last_test_tx(const std::string_view server_id, TestTxPacket* const out) {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (out == nullptr) {
        return false;
    }
    ServerRuntime* const runtime = find_server(server_id);
    if (runtime == nullptr) {
        return false;
    }
    *out = runtime->last_tx;
    runtime->last_tx = {};
    return out->valid;
}

bool DhcpServerManager::snapshot_server(const std::string_view server_id, ServerStatusSnapshot* const out) const {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (out == nullptr) {
        return false;
    }
    const ServerRuntime* const runtime = find_server(server_id);
    if (runtime == nullptr) {
        return false;
    }
    *out = {};
    out->valid = true;
    out->server_id = runtime->section->raw_view().section_name();
    out->enabled = runtime->config.enabled;
    out->config_valid = runtime->config_valid;
    out->runtime_active = runtime->runtime_active;
    out->interface = runtime->config.interface;
    out->pool = runtime->config.pool;
    out->interface_valid = runtime->interface_valid;
    out->pool_valid = runtime->pool_valid;
    out->server_ip = runtime->bound_interface.ipv4;
    out->subnet_mask = runtime->pool_snapshot.subnet_mask;
    out->pool_generation = runtime->pool_snapshot.generation;
    out->session_capacity = kSessionSlotsPerServer;
    out->send_router = runtime->config.send_router;
    out->send_dns = runtime->config.send_dns;
    out->send_ntp = runtime->config.send_ntp;
    out->domain_name = runtime->config.domain_name;
    out->mtu_active = runtime->config.mtu_active;
    out->mtu = runtime->config.mtu;
    for (const auto& slot : runtime->sessions) {
        if (!slot.used) {
            continue;
        }
        if (slot.last_known_state == SessionLeaseState::Committed) {
            ++out->lease_count;
        } else if (slot.last_known_state == SessionLeaseState::Offered) {
            ++out->offer_count;
        }
    }
    return true;
}

size_t DhcpServerManager::visit_leases(
    const std::string_view server_id,
    const uint64_t now_ms,
    LeaseVisitor visitor,
    void* const user_ctx
) const {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    const ServerRuntime* const runtime = find_server(server_id);
    if (runtime == nullptr || pool_manager_ == nullptr) {
        return 0u;
    }
    struct Context final {
        const DhcpServerManager* self = nullptr;
        const ServerRuntime* runtime = nullptr;
        uint64_t now_ms = 0u;
        size_t total = 0u;
        LeaseVisitor visitor = nullptr;
        void* user_ctx = nullptr;
    } ctx{};
    ctx.self = this;
    ctx.runtime = runtime;
    ctx.now_ms = now_ms;
    ctx.visitor = visitor;
    ctx.user_ctx = user_ctx;
    const auto allocation_visitor = [](const pool::PoolAllocationEntryView& entry, void* const user_ctx) -> bool {
        auto* const ctx = static_cast<Context*>(user_ctx);
        if (ctx == nullptr || ctx->runtime == nullptr) {
            return false;
        }
        if (entry.client.client_id_len < 3u || entry.client.client_id[0] != kClientMarker ||
            entry.client.client_id[1] != ctx->runtime->server_index) {
            return true;
        }
        LeaseView view{};
        view.valid = true;
        view.state = entry.allocation.state;
        view.ip = entry.allocation.ip_start;
        view.expires_infinite = entry.allocation.expires_at_ms == std::numeric_limits<uint64_t>::max();
        view.expires_in_s = view.expires_infinite ? 0u : ms_to_expiry_s(ctx->now_ms, entry.allocation.expires_at_ms);
        view.client_id_kind = static_cast<ClientIdKind>(entry.client.client_id[2]);
        view.client_id_hex = bytes_to_hex(entry.client.client_id.data(), entry.client.client_id_len);
        if (entry.client.mac_valid) {
            view.mac = bytes_to_hex(entry.client.mac.data(), entry.client.mac.size());
        }
        view.pool_generation = entry.allocation.generation;
        const SessionSlot* const slot = ctx->self->find_session(*ctx->runtime, entry.client);
        if (slot != nullptr && slot->hostname_valid) {
            view.hostname = slot->hostname.data();
        }
        ++ctx->total;
        return ctx->visitor == nullptr || ctx->visitor(view, ctx->user_ctx);
    };
    (void)pool_manager_->visit_allocations(runtime->config.pool, allocation_visitor, &ctx);
    return ctx.total;
}

size_t DhcpServerManager::list_leases(
    const std::string_view server_id,
    LeaseView* const out,
    const size_t max_count,
    const uint64_t now_ms
) const {
    struct ListContext final {
        LeaseView* out = nullptr;
        size_t max_count = 0u;
        size_t emitted = 0u;
    } ctx{};
    ctx.out = out;
    ctx.max_count = max_count;
    const auto copier = [](const LeaseView& lease, void* const user_ctx) -> bool {
        auto* const ctx = static_cast<ListContext*>(user_ctx);
        if (ctx == nullptr) {
            return false;
        }
        if (ctx->out != nullptr && ctx->emitted < ctx->max_count) {
            ctx->out[ctx->emitted] = lease;
        }
        ++ctx->emitted;
        return true;
    };
    return visit_leases(server_id, now_ms, copier, &ctx);
}

DhcpServerManager::ServerRuntime* DhcpServerManager::find_server(const std::string_view server_id) {
    for (size_t i = 0; i < server_count_; ++i) {
        ServerRuntime& runtime = servers_[i];
        if (runtime.used && server_id == runtime.section->raw_view().section_name()) {
            return &runtime;
        }
    }
    return nullptr;
}

const DhcpServerManager::ServerRuntime* DhcpServerManager::find_server(const std::string_view server_id) const {
    return const_cast<DhcpServerManager*>(this)->find_server(server_id);
}

bool DhcpServerManager::same_binding_identity(const ServerRuntime& runtime, const cfg::DhcpServerStaticConfig& config) {
    return runtime.config.enabled == config.enabled && runtime.config.interface == config.interface && runtime.config.pool == config.pool;
}

bool DhcpServerManager::binding_identity_active(const cfg::DhcpServerStaticConfig& config, const bool config_valid) {
    return config_valid && config.enabled && !config.interface.empty() && !config.pool.empty();
}

bool same_bound_interface_identity(const BoundDhcpInterface& lhs, const BoundDhcpInterface& rhs) {
    return lhs.valid == rhs.valid && lhs.name == rhs.name && lhs.lwip_netif == rhs.lwip_netif && lhs.ipv4 == rhs.ipv4 &&
           lhs.subnet_mask == rhs.subnet_mask;
}

bool DhcpServerManager::update_binding(ServerRuntime& runtime) {
#if PRF_NET_DHCP_HAS_LWIP_UDP
    if (!runtime.runtime_active) {
        stop_binding(runtime);
        return false;
    }
    if (runtime.pcb != nullptr && runtime.bound && runtime.pcb_netif == runtime.bound_interface.lwip_netif &&
        runtime.pcb_server_ip == runtime.bound_interface.ipv4) {
        return true;
    }
    stop_binding(runtime);
    LOCK_TCPIP_CORE();
    runtime.pcb = udp_new();
    if (runtime.pcb == nullptr) {
        UNLOCK_TCPIP_CORE();
        PRF_LOG_ERROR(
            "dhcp server %s bind failed: udp_new returned nullptr",
            runtime.section->raw_view().section_name()
        );
        return false;
    }
    udp_bind_netif(runtime.pcb, runtime.bound_interface.lwip_netif);
    ip_addr_t local{};
    ip4_from_u32_be(runtime.bound_interface.ipv4, &local);
    const err_t bind_err = udp_bind(runtime.pcb, &local, wire::kServerPort);
    if (bind_err != ERR_OK) {
        UNLOCK_TCPIP_CORE();
        PRF_LOG_ERROR(
            "dhcp server %s bind failed: if=%s local=%s port=%u err=%d",
            runtime.section->raw_view().section_name(),
            runtime.config.interface.c_str(),
            format_ipv4(runtime.bound_interface.ipv4).c_str(),
            static_cast<unsigned>(wire::kServerPort),
            static_cast<int>(bind_err)
        );
        stop_binding(runtime);
        return false;
    }
    udp_recv(runtime.pcb, &DhcpServerManager::recv_callback, &runtime);
    UNLOCK_TCPIP_CORE();
    runtime.pcb_netif = runtime.bound_interface.lwip_netif;
    runtime.pcb_server_ip = runtime.bound_interface.ipv4;
    runtime.bound = true;
    const std::string lwip_ifname = format_lwip_ifname(runtime.bound_interface.lwip_netif);
    PRF_LOG_INFO(
        "dhcp server %s active: if=%s lwip=%s pool=%s bind=%s:%u local=%s",
        runtime.section->raw_view().section_name(),
        runtime.config.interface.c_str(),
        lwip_ifname.c_str(),
        runtime.config.pool.c_str(),
        format_ipv4(runtime.bound_interface.ipv4).c_str(),
        static_cast<unsigned>(wire::kServerPort),
        format_ipv4(runtime.bound_interface.ipv4).c_str()
    );
    return true;
#else
    (void)runtime;
    return true;
#endif
}

void DhcpServerManager::stop_binding(ServerRuntime& runtime) {
#if PRF_NET_DHCP_HAS_LWIP_UDP
    if (runtime.pcb != nullptr) {
        LOCK_TCPIP_CORE();
        udp_recv(runtime.pcb, nullptr, nullptr);
        udp_remove(runtime.pcb);
        UNLOCK_TCPIP_CORE();
        runtime.pcb = nullptr;
    }
#endif
    runtime.bound = false;
    runtime.pcb_netif = nullptr;
    runtime.pcb_server_ip = 0u;
}

void DhcpServerManager::refresh_server(ServerRuntime& runtime, const uint64_t now_ms) {
    const cfg::DhcpServerStaticConfig previous_config = runtime.config;
    const bool previous_config_valid = runtime.config_valid;
    const bool previous_interface_valid = runtime.interface_valid;
    const BoundDhcpInterface previous_bound_interface = runtime.bound_interface;
    const auto parsed = cfg::parse_dhcp_server_config(*runtime.section);
    const bool previous_identity_active = binding_identity_active(previous_config, previous_config_valid);
    const bool next_identity_active = parsed.has_value() && binding_identity_active(*parsed, true);
    const bool config_changed = previous_identity_active && (!next_identity_active || !same_binding_identity(runtime, *parsed));
    const std::string_view initial_cleanup_pool = config_changed ? std::string_view(previous_config.pool) : std::string_view{};
    runtime.config_valid = parsed.has_value();
    runtime.config = parsed.value_or(cfg::DhcpServerStaticConfig{});
    runtime.interface_valid = false;
    runtime.pool_valid = false;
    runtime.runtime_active = false;
    runtime.bound_interface = {};
    runtime.pool_snapshot = {};

    if (!runtime.config_valid || !runtime.config.enabled || interface_provider_ == nullptr || pool_manager_ == nullptr) {
        release_server_allocations(runtime, config_changed, initial_cleanup_pool);
        stop_binding(runtime);
        refresh_metadata(runtime, now_ms);
        return;
    }

    runtime.interface_valid = interface_provider_->snapshot_bound_interface(runtime.config.interface, &runtime.bound_interface) &&
                              runtime.bound_interface.valid && runtime.bound_interface.lwip_netif != nullptr && runtime.bound_interface.ipv4 != 0u;
    const bool binding_changed =
        previous_identity_active && previous_interface_valid &&
        (!runtime.interface_valid || !same_bound_interface_identity(previous_bound_interface, runtime.bound_interface));
    const bool release_committed = config_changed || binding_changed;
    const std::string_view cleanup_pool = release_committed ? std::string_view(previous_config.pool) : std::string_view{};
    runtime.pool_valid = pool_manager_->snapshot_pool(runtime.config.pool, &runtime.pool_snapshot) && runtime.pool_snapshot.valid;
    if (!runtime.interface_valid || !runtime.pool_valid) {
        release_server_allocations(runtime, release_committed, cleanup_pool);
        stop_binding(runtime);
        refresh_metadata(runtime, now_ms);
        return;
    }
    if (!in_same_subnet(runtime.bound_interface.ipv4, runtime.pool_snapshot.ip_start, runtime.pool_snapshot.subnet_mask)) {
        release_server_allocations(runtime, release_committed, cleanup_pool);
        stop_binding(runtime);
        refresh_metadata(runtime, now_ms);
        return;
    }

    if (ip_in_pool(runtime.pool_snapshot, runtime.bound_interface.ipv4)) {
        BoundIpMatchContext ctx{};
        ctx.interface_name = runtime.config.interface;
        ctx.target_ip = runtime.bound_interface.ipv4;
        (void)pool_manager_->visit_allocations(runtime.config.pool, &find_bound_ip_match_visitor, &ctx);
        if (!ctx.match) {
            release_server_allocations(runtime, release_committed, cleanup_pool);
            stop_binding(runtime);
            refresh_metadata(runtime, now_ms);
            return;
        }
    }

    runtime.runtime_active = true;
    if (!update_binding(runtime)) {
        runtime.runtime_active = false;
        release_server_allocations(runtime, release_committed, cleanup_pool);
        stop_binding(runtime);
        refresh_metadata(runtime, now_ms);
        return;
    }
    refresh_metadata(runtime, now_ms);
}

void DhcpServerManager::refresh_metadata(ServerRuntime& runtime, const uint64_t now_ms) {
    if (pool_manager_ == nullptr || runtime.config.pool.empty()) {
        for (auto& slot : runtime.sessions) {
            if (slot.last_known_state == SessionLeaseState::Offered) {
                slot = {};
            }
        }
        return;
    }

    struct Context final {
        ServerRuntime* runtime = nullptr;
    } ctx{};
    ctx.runtime = &runtime;
    const auto visitor = [](const pool::PoolAllocationEntryView& entry, void* const user_ctx) -> bool {
        auto* const ctx = static_cast<Context*>(user_ctx);
        if (ctx == nullptr || ctx->runtime == nullptr) {
            return false;
        }
        for (auto& slot : ctx->runtime->sessions) {
            if (!slot.used || !pool::pool_client_identity_equals(slot.client, entry.client)) {
                continue;
            }
            slot.last_known_ip = entry.allocation.ip_start;
            slot.pool_generation = entry.allocation.generation;
            slot.last_known_state =
                entry.allocation.state == pool::PoolAllocationState::Committed ? SessionLeaseState::Committed : SessionLeaseState::Offered;
            break;
        }
        return true;
    };
    for (auto& slot : runtime.sessions) {
        if (!slot.used) {
            continue;
        }
        slot.last_known_state = SessionLeaseState::None;
    }
    (void)pool_manager_->visit_allocations(runtime.config.pool, visitor, &ctx);
    for (auto& slot : runtime.sessions) {
        if (!slot.used) {
            continue;
        }
        const bool found = slot.last_known_state != SessionLeaseState::None;
        if (!found) {
            slot = {};
            continue;
        }
        if (slot.last_seen_ms + (runtime.config.lease_time_s * 1000ull) < now_ms && slot.last_known_state != SessionLeaseState::Committed) {
            slot = {};
        }
    }
}

bool DhcpServerManager::process_packet(ServerRuntime& runtime, const wire::ParsedMessage& request, const uint64_t now_ms) {
    if (!runtime.runtime_active || !request.ethernet_client) {
        return false;
    }
    switch (request.message_type) {
        case wire::MessageType::Discover:
            return process_discover(runtime, request, now_ms);
        case wire::MessageType::Request:
            return process_request(runtime, request, now_ms);
        case wire::MessageType::Release:
        case wire::MessageType::Decline:
            return process_release_like(runtime, request, now_ms);
        default:
            return false;
    }
}

bool DhcpServerManager::process_discover(ServerRuntime& runtime, const wire::ParsedMessage& request, const uint64_t now_ms) {
    pool::PoolClientIdentity client{};
    ClientIdKind kind = ClientIdKind::None;
    if (!build_client_identity(runtime, request, &client, &kind)) {
        return false;
    }
    pool::PoolAllocation allocation{};
    if (!pool_manager_->offer_temporary(
            runtime.config.pool,
            client,
            1u,
            now_ms + static_cast<uint64_t>(runtime.config.offer_timeout_s) * 1000ull,
            &allocation
        )) {
        PRF_LOG_WARNING(
            "dhcp server %s offer skipped: pool=%s exhausted_or_unavailable ip_start=%s size=%lu",
            runtime.section->raw_view().section_name(),
            runtime.config.pool.c_str(),
            format_ipv4(runtime.pool_snapshot.ip_start).c_str(),
            static_cast<unsigned long>(runtime.pool_snapshot.ip_size)
        );
        return false;
    }
    SessionSlot* const slot = upsert_session(runtime, client, now_ms);
    if (slot != nullptr) {
        slot->mac = request.mac;
        slot->hostname_valid = request.hostname_present;
        if (request.hostname_present) {
            std::snprintf(slot->hostname.data(), slot->hostname.size(), "%s", reinterpret_cast<const char*>(request.hostname.data()));
        }
        slot->last_xid = request.xid;
        slot->last_known_ip = allocation.ip_start;
        slot->last_known_state = SessionLeaseState::Offered;
        slot->pool_generation = allocation.generation;
        slot->client_id_kind = kind;
    }
    PRF_LOG_DEBUG(
        "dhcp server %s offer: ip=%s client=%s timeout=%lus",
        runtime.section->raw_view().section_name(),
        format_ipv4(allocation.ip_start).c_str(),
        bytes_to_hex(client.client_id.data(), client.client_id_len).c_str(),
        static_cast<unsigned long>(runtime.config.offer_timeout_s)
    );
    return emit_reply(runtime, request, allocation, wire::MessageType::Offer);
}

bool DhcpServerManager::process_request(ServerRuntime& runtime, const wire::ParsedMessage& request, const uint64_t now_ms) {
    if (request.server_identifier_present && request.server_identifier != runtime.bound_interface.ipv4) {
        return false;
    }
    const uint32_t target_ip = request.requested_ip_present ? request.requested_ip : request.ciaddr;
    if (target_ip == 0u) {
        return false;
    }

    pool::PoolClientIdentity client{};
    ClientIdKind kind = ClientIdKind::None;
    if (!build_client_identity(runtime, request, &client, &kind)) {
        return false;
    }

    pool::PoolAllocation allocation{};
    bool committed = pool_manager_->commit_offer(
        runtime.config.pool,
        client,
        target_ip,
        now_ms + static_cast<uint64_t>(runtime.config.lease_time_s) * 1000ull,
        &allocation
    );
    if (!committed) {
        if (!pool_manager_->acquire_committed(
                runtime.config.pool,
                client,
                1u,
                now_ms + static_cast<uint64_t>(runtime.config.lease_time_s) * 1000ull,
                &allocation
            ) ||
            allocation.ip_start != target_ip) {
            pool::PoolAllocation nak{};
            nak.valid = true;
            return emit_reply(runtime, request, nak, wire::MessageType::Nak);
        }
        (void)pool_manager_->renew_allocation(
            runtime.config.pool,
            client,
            now_ms + static_cast<uint64_t>(runtime.config.lease_time_s) * 1000ull
        );
    }

    SessionSlot* const slot = upsert_session(runtime, client, now_ms);
    if (slot != nullptr) {
        slot->mac = request.mac;
        slot->hostname_valid = request.hostname_present;
        if (request.hostname_present) {
            std::snprintf(slot->hostname.data(), slot->hostname.size(), "%s", reinterpret_cast<const char*>(request.hostname.data()));
        }
        slot->last_xid = request.xid;
        slot->last_known_ip = allocation.ip_start;
        slot->last_known_state = SessionLeaseState::Committed;
        slot->pool_generation = allocation.generation;
        slot->client_id_kind = kind;
    }
    PRF_LOG_INFO(
        "dhcp server %s lease: ip=%s client=%s lease=%lus",
        runtime.section->raw_view().section_name(),
        format_ipv4(allocation.ip_start).c_str(),
        bytes_to_hex(client.client_id.data(), client.client_id_len).c_str(),
        static_cast<unsigned long>(runtime.config.lease_time_s)
    );
    return emit_reply(runtime, request, allocation, wire::MessageType::Ack);
}

bool DhcpServerManager::process_release_like(ServerRuntime& runtime, const wire::ParsedMessage& request, const uint64_t now_ms) {
    (void)now_ms;
    pool::PoolClientIdentity client{};
    ClientIdKind kind = ClientIdKind::None;
    if (!build_client_identity(runtime, request, &client, &kind)) {
        return false;
    }
    (void)kind;
    (void)pool_manager_->release_allocation(runtime.config.pool, client);
    if (SessionSlot* const slot = find_session(runtime, client)) {
        *slot = {};
    }
    runtime.last_tx = {};
    return true;
}

bool DhcpServerManager::emit_reply(
    ServerRuntime& runtime,
    const wire::ParsedMessage& request,
    const pool::PoolAllocation& allocation,
    const wire::MessageType message_type
) {
    wire::ReplySpec spec{};
    spec.message_type = message_type;
    spec.xid = request.xid;
    spec.flags = request.flags;
    spec.ciaddr = request.ciaddr;
    spec.yiaddr = allocation.ip_start;
    spec.giaddr = request.giaddr;
    spec.mac = request.mac;
    spec.server_identifier = runtime.bound_interface.ipv4;
    spec.subnet_mask = runtime.pool_snapshot.subnet_mask;
    spec.router_active = runtime.config.send_router && runtime.bound_interface.ipv4 != 0u;
    spec.router = runtime.bound_interface.ipv4;
    spec.dns_active = runtime.config.send_dns && runtime.pool_snapshot.dns_active;
    spec.dns_server = runtime.pool_snapshot.dns_server;
    spec.domain_name = runtime.config.domain_name;
    spec.mtu_active = runtime.config.mtu_active;
    spec.mtu = runtime.config.mtu;
    spec.lease_time_s = runtime.config.lease_time_s;
    if (runtime.config.send_ntp) {
        if (runtime.config.ntp_server1_active) {
            spec.ntp_servers[spec.ntp_server_count++] = runtime.config.ntp_server1;
        }
        if (runtime.config.ntp_server2_active) {
            spec.ntp_servers[spec.ntp_server_count++] = runtime.config.ntp_server2;
        }
    }

    runtime.last_tx = {};
    runtime.last_tx.valid = wire::encode_reply(spec, &runtime.last_tx.bytes, &runtime.last_tx.size);
    runtime.last_tx.server_id = runtime.section->raw_view().section_name();
    wire::ReplyDestination dst = wire::select_reply_destination(request, spec.yiaddr);
    if (request.giaddr == 0u && request.ciaddr == 0u && !dst.broadcast) {
        dst.ipv4 = wire::kBroadcastIpv4;
        dst.broadcast = true;
    }
    runtime.last_tx.destination_ip = dst.ipv4;
    runtime.last_tx.destination_broadcast = dst.broadcast;
#if PRF_NET_DHCP_HAS_LWIP_UDP
    if (runtime.pcb != nullptr && runtime.last_tx.valid) {
        ip_addr_t remote{};
        ip4_from_u32_be(dst.ipv4, &remote);
        pbuf* const response = pbuf_alloc(PBUF_TRANSPORT, static_cast<u16_t>(runtime.last_tx.size), PBUF_RAM);
        if (response != nullptr) {
            if (pbuf_take(response, runtime.last_tx.bytes.data(), static_cast<u16_t>(runtime.last_tx.size)) == ERR_OK) {
                LOCK_TCPIP_CORE();
                (void)udp_sendto(runtime.pcb, response, &remote, wire::kClientPort);
                UNLOCK_TCPIP_CORE();
            }
            pbuf_free(response);
        }
    }
#endif
    return runtime.last_tx.valid;
}

void DhcpServerManager::recv_callback(
    void* const arg,
    udp_pcb* const,
    pbuf* const packet,
    const ip_addr_t* const addr,
    const uint16_t port
) {
#if PRF_NET_DHCP_HAS_LWIP_UDP
    auto* const runtime = static_cast<ServerRuntime*>(arg);
    (void)addr;
    (void)port;
    if (runtime == nullptr || runtime->owner == nullptr || packet == nullptr) {
        if (packet != nullptr) {
            pbuf_free(packet);
        }
        return;
    }
    if (packet->tot_len == 0u || packet->tot_len > runtime->rx_scratch.size()) {
        pbuf_free(packet);
        return;
    }
    const u16_t packet_len = packet->tot_len;
    const u16_t copied = pbuf_copy_partial(packet, runtime->rx_scratch.data(), packet_len, 0u);
    pbuf_free(packet);
    if (copied != packet_len) {
        return;
    }
    wire::ParsedMessage request{};
    if (!wire::parse_message(std::span<const uint8_t>(runtime->rx_scratch.data(), copied), &request) || !request.valid) {
        return;
    }
    PRF_LOG_DEBUG(
        "dhcp server %s rx: type=%u ciaddr=%s yiaddr=%s",
        runtime->section->raw_view().section_name(),
        static_cast<unsigned>(request.message_type),
        format_ipv4(request.ciaddr).c_str(),
        format_ipv4(request.yiaddr).c_str()
    );
    std::lock_guard<prf::config::SpinMutex> lock(runtime->owner->mutex_);
    (void)runtime->owner->process_packet(*runtime, request, prf::hal::time::now_ms());
#else
    (void)arg;
    (void)packet;
    (void)addr;
    (void)port;
#endif
}

void DhcpServerManager::release_server_allocations(
    ServerRuntime& runtime,
    const bool release_committed,
    const std::string_view pool_name
) {
    const std::string_view target_pool = pool_name.empty() ? std::string_view(runtime.config.pool) : pool_name;
    if (pool_manager_ == nullptr || target_pool.empty()) {
        return;
    }
    for (;;) {
        ReleaseSearchContext ctx{};
        ctx.server_index = runtime.server_index;
        ctx.release_committed = release_committed;
        (void)pool_manager_->visit_allocations(target_pool, &find_releasable_allocation_visitor, &ctx);
        if (!ctx.found) {
            break;
        }
        (void)pool_manager_->release_allocation(target_pool, ctx.client);
    }
}

bool DhcpServerManager::build_client_identity(
    ServerRuntime& runtime,
    const wire::ParsedMessage& request,
    pool::PoolClientIdentity* const out,
    ClientIdKind* const out_kind
) const {
    if (out == nullptr || out_kind == nullptr) {
        return false;
    }
    *out = {};
    *out_kind = ClientIdKind::None;
    out->client_id[0] = kClientMarker;
    out->client_id[1] = runtime.server_index;

    if (request.client_identifier_len >= 1u && request.client_identifier_len <= 29u) {
        out->client_id[2] = static_cast<uint8_t>(ClientIdKind::RawOption61);
        std::memcpy(out->client_id.data() + 3u, request.client_identifier.data(), request.client_identifier_len);
        out->client_id_len = static_cast<uint8_t>(3u + request.client_identifier_len);
        *out_kind = ClientIdKind::RawOption61;
    } else if (request.client_identifier_len > 29u) {
        out->client_id[2] = static_cast<uint8_t>(ClientIdKind::HashedOption61);
        const uint64_t hash = fnv1a64(std::span<const uint8_t>(request.client_identifier.data(), request.client_identifier_len));
        for (size_t i = 0; i < 8u; ++i) {
            out->client_id[3u + i] = static_cast<uint8_t>((hash >> ((7u - i) * 8u)) & 0xFFu);
        }
        out->client_id[11] = static_cast<uint8_t>((request.client_identifier_len >> 8) & 0xFFu);
        out->client_id[12] = static_cast<uint8_t>(request.client_identifier_len & 0xFFu);
        out->client_id_len = 13u;
        *out_kind = ClientIdKind::HashedOption61;
    } else {
        out->client_id[2] = static_cast<uint8_t>(ClientIdKind::MacFallback);
        std::memcpy(out->client_id.data() + 3u, request.mac.data(), request.mac.size());
        out->client_id_len = 9u;
        *out_kind = ClientIdKind::MacFallback;
    }
    out->mac_valid = true;
    out->mac = request.mac;
    return true;
}

DhcpServerManager::SessionSlot* DhcpServerManager::upsert_session(
    ServerRuntime& runtime,
    const pool::PoolClientIdentity& client,
    const uint64_t now_ms
) {
    if (SessionSlot* const existing = find_session(runtime, client)) {
        existing->last_seen_ms = now_ms;
        return existing;
    }
    SessionSlot* candidate = nullptr;
    for (auto& slot : runtime.sessions) {
        if (!slot.used) {
            candidate = &slot;
            break;
        }
        if (slot.last_known_state != SessionLeaseState::Committed) {
            if (candidate == nullptr || slot.last_seen_ms < candidate->last_seen_ms) {
                candidate = &slot;
            }
        }
    }
    if (candidate == nullptr) {
        return nullptr;
    }
    *candidate = {};
    candidate->used = true;
    candidate->client = client;
    candidate->last_seen_ms = now_ms;
    return candidate;
}

DhcpServerManager::SessionSlot* DhcpServerManager::find_session(ServerRuntime& runtime, const pool::PoolClientIdentity& client) {
    for (auto& slot : runtime.sessions) {
        if (slot.used && pool::pool_client_identity_equals(slot.client, client)) {
            return &slot;
        }
    }
    return nullptr;
}

const DhcpServerManager::SessionSlot* DhcpServerManager::find_session(
    const ServerRuntime& runtime,
    const pool::PoolClientIdentity& client
) const {
    return const_cast<DhcpServerManager*>(this)->find_session(const_cast<ServerRuntime&>(runtime), client);
}

}  // namespace prf::net::dhcps
