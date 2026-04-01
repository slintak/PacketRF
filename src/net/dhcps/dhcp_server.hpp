#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <string_view>

#include "config/spin_mutex.hpp"
#include "net/dhcps/dhcp_server_config.hpp"
#include "net/dhcps/dhcp_wire.hpp"
#include "net/pool/pool_manager.hpp"

struct netif;
struct udp_pcb;
struct pbuf;
#if __has_include("lwip/ip_addr.h")
extern "C" {
#include "lwip/ip_addr.h"
}
#else
struct ip_addr_t;
#endif

/// DHCP server runtime bound to pool-managed allocations.
namespace prf::net::dhcps {

struct BoundDhcpInterface final {
    bool valid = false;
    std::string_view name{};
    struct netif* lwip_netif = nullptr;
    uint32_t ipv4 = 0u;
    uint32_t subnet_mask = 0u;
    bool link_up = false;
    uint32_t revision = 0u;
};

class IDhcpInterfaceBindingProvider {
public:
    virtual ~IDhcpInterfaceBindingProvider() = default;
    virtual bool snapshot_bound_interface(std::string_view iface_name, BoundDhcpInterface* out) = 0;
};

enum class ClientIdKind : uint8_t {
    None = 0u,
    RawOption61 = 1u,
    MacFallback = 2u,
    HashedOption61 = 3u,
};

enum class SessionLeaseState : uint8_t {
    None = 0u,
    Offered,
    Committed,
};

struct LeaseView final {
    bool valid = false;
    pool::PoolAllocationState state = pool::PoolAllocationState::Offered;
    uint32_t ip = 0u;
    uint64_t expires_in_s = 0u;
    bool expires_infinite = false;
    ClientIdKind client_id_kind = ClientIdKind::None;
    std::string client_id_hex{};
    std::string mac{};
    std::string hostname{};
    uint32_t pool_generation = 0u;
};

struct ServerStatusSnapshot final {
    bool valid = false;
    std::string server_id{};
    bool enabled = false;
    bool config_valid = false;
    bool runtime_active = false;
    std::string interface{};
    std::string pool{};
    bool interface_valid = false;
    bool pool_valid = false;
    uint32_t server_ip = 0u;
    uint32_t subnet_mask = 0u;
    uint32_t pool_generation = 0u;
    size_t lease_count = 0u;
    size_t offer_count = 0u;
    size_t session_capacity = 0u;
    bool send_router = false;
    bool send_dns = false;
    bool send_ntp = false;
    std::string domain_name{};
    bool mtu_active = false;
    uint16_t mtu = 0u;
};

struct TestTxPacket final {
    bool valid = false;
    std::string server_id{};
    uint32_t destination_ip = 0u;
    bool destination_broadcast = false;
    size_t size = 0u;
    std::array<uint8_t, wire::kMaxReplyBytes> bytes{};
};

class DhcpServerManager final {
public:
    using LeaseVisitor = bool (*)(const LeaseView& lease, void* user_ctx);

    static constexpr size_t kMaxServers = 4u;
    static constexpr size_t kSessionSlotsPerServer = 8u;

    bool init(
        std::span<cfg::DhcpServerConfigSection* const> sections,
        pool::Ipv4PoolManager& pool_manager,
        IDhcpInterfaceBindingProvider& interface_provider
    );
    void service(uint64_t now_ms);

    bool handle_test_packet(std::string_view server_id, std::span<const uint8_t> bytes, uint64_t now_ms);
    bool take_last_test_tx(std::string_view server_id, TestTxPacket* out);

    bool snapshot_server(std::string_view server_id, ServerStatusSnapshot* out) const;
    size_t list_leases(std::string_view server_id, LeaseView* out, size_t max_count, uint64_t now_ms) const;
    size_t visit_leases(std::string_view server_id, uint64_t now_ms, LeaseVisitor visitor, void* user_ctx) const;

private:
    struct SessionSlot final {
        bool used = false;
        pool::PoolClientIdentity client{};
        std::array<uint8_t, 6> mac{};
        std::array<char, wire::kMaxHostnameLen> hostname{};
        bool hostname_valid = false;
        uint32_t last_xid = 0u;
        uint64_t last_seen_ms = 0u;
        uint32_t last_known_ip = 0u;
        SessionLeaseState last_known_state = SessionLeaseState::None;
        uint32_t pool_generation = 0u;
        ClientIdKind client_id_kind = ClientIdKind::None;
    };

    struct ServerRuntime final {
        DhcpServerManager* owner = nullptr;
        bool used = false;
        cfg::DhcpServerConfigSection* section = nullptr;
        uint8_t server_index = 0u;
        cfg::DhcpServerStaticConfig config{};
        bool config_valid = false;
        bool runtime_active = false;
        bool interface_valid = false;
        bool pool_valid = false;
        bool bound = false;
        struct udp_pcb* pcb = nullptr;
        struct netif* pcb_netif = nullptr;
        uint32_t pcb_server_ip = 0u;
        BoundDhcpInterface bound_interface{};
        pool::PoolSnapshot pool_snapshot{};
        TestTxPacket last_tx{};
        std::array<uint8_t, wire::kMaxReplyBytes> rx_scratch{};
        std::array<SessionSlot, kSessionSlotsPerServer> sessions{};
    };

    ServerRuntime* find_server(std::string_view server_id);
    const ServerRuntime* find_server(std::string_view server_id) const;
    static bool same_binding_identity(const ServerRuntime& runtime, const cfg::DhcpServerStaticConfig& config);
    static bool binding_identity_active(const cfg::DhcpServerStaticConfig& config, bool config_valid);
    bool update_binding(ServerRuntime& runtime);
    void stop_binding(ServerRuntime& runtime);
    void refresh_server(ServerRuntime& runtime, uint64_t now_ms);
    void refresh_metadata(ServerRuntime& runtime, uint64_t now_ms);
    bool process_packet(ServerRuntime& runtime, const wire::ParsedMessage& request, uint64_t now_ms);
    bool process_discover(ServerRuntime& runtime, const wire::ParsedMessage& request, uint64_t now_ms);
    bool process_request(ServerRuntime& runtime, const wire::ParsedMessage& request, uint64_t now_ms);
    bool process_release_like(ServerRuntime& runtime, const wire::ParsedMessage& request, uint64_t now_ms);
    bool emit_reply(ServerRuntime& runtime, const wire::ParsedMessage& request, const pool::PoolAllocation& allocation, wire::MessageType message_type);
    static void recv_callback(void* arg, struct udp_pcb* pcb, struct pbuf* packet, const ip_addr_t* remote_addr, uint16_t remote_port);
    void release_server_allocations(ServerRuntime& runtime, bool release_committed, std::string_view pool_name = {});
    bool build_client_identity(ServerRuntime& runtime, const wire::ParsedMessage& request, pool::PoolClientIdentity* out, ClientIdKind* out_kind) const;
    SessionSlot* upsert_session(ServerRuntime& runtime, const pool::PoolClientIdentity& client, uint64_t now_ms);
    SessionSlot* find_session(ServerRuntime& runtime, const pool::PoolClientIdentity& client);
    const SessionSlot* find_session(const ServerRuntime& runtime, const pool::PoolClientIdentity& client) const;

    pool::Ipv4PoolManager* pool_manager_ = nullptr;
    IDhcpInterfaceBindingProvider* interface_provider_ = nullptr;
    mutable prf::config::SpinMutex mutex_{};
    std::array<ServerRuntime, kMaxServers> servers_{};
    size_t server_count_ = 0u;
    bool initialized_ = false;
};

}  // namespace prf::net::dhcps
