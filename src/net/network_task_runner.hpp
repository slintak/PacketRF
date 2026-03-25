#pragma once

#include <cstddef>
#include <cstdint>
#include <array>
#include <span>
#include <string_view>

#include "net/lwip/runtime.hpp"
#include "net/network_runtime_registry.hpp"
#include "net/dhcps/dhcp_server.hpp"
#include "net/eth/netif.hpp"
#include "net/parp/route_policy_builder.hpp"
#include "net/pool/pool_manager.hpp"
#include "net/ppp/pppos.hpp"
#include "system/task_health.hpp"

namespace prf::net {

/// One effective IPv4 configuration snapshot for a named Ethernet-like interface.
struct EthernetLikeConfigSnapshot final {
    const char* iface_name = nullptr;
    Ipv4NetifConfig config{};
    bool route_eligible = true;
};

/// Provides current IPv4 netif configuration for lwIP and PPPoS bootstrap values.
///
/// A scenario-specific adapter implements this interface and translates protocol
/// runtime state into generic network stack inputs. This keeps `src/net` free
/// of compile-time coupling to any particular radio module.
class INetworkConfigProvider {
public:
    virtual ~INetworkConfigProvider() = default;

    /// Captures current networking config snapshot.
    /// @param netif_cfg Output npX/lwIP netif config.
    /// @param eth_like_cfgs Output list for Ethernet-like interfaces (`us0`, `et1`, ...).
    /// @param out_eth_like_count Number of valid entries written to `eth_like_cfgs`.
    /// @param ppp_cfg Output PPP local and peer addressing config.
    /// @return true when snapshot was produced successfully. Individual
    /// interface validity is carried inside output structs.
    virtual bool snapshot_ipv4_config(
        Ipv4NetifConfig* netif_cfg,
        std::span<EthernetLikeConfigSnapshot> eth_like_cfgs,
        size_t* out_eth_like_count,
        PppIpv4Config* ppp_cfg
    ) = 0;

};

/// Provides the primary routed IPv4 interface snapshot consumed by the network stack.
///
/// In the current PacketRF profile this is the NPR-side `np2` interface, but the
/// surrounding host-side service interfaces (`us0`, optional `ppp1`) are kept
/// outside protocol modules and composed separately in `src/net`.
class IPrimaryNetifConfigProvider {
public:
    virtual ~IPrimaryNetifConfigProvider() = default;

    /// Captures the current primary interface IPv4 snapshot.
    virtual bool snapshot_primary_ipv4_config(Ipv4NetifConfig* netif_cfg) = 0;
};

/// Generic networking task runner.
/// Drives lwIP init, netif apply, downlink packet injection, and one-time PPPoS init.
class NetworkTaskRunner final {
public:
    static constexpr size_t kMaxEthernetLikeInterfaces = 4u;
    static constexpr size_t kMaxIfaceNameBytes = 16u;

    /// Constructs network task runner.
    /// @param config_provider Source of current network addressing/configuration.
    /// @param ipv4_link_adapter Packet bridge between transport stack and radio runtime.
    NetworkTaskRunner(
        INetworkConfigProvider& config_provider,
        Ipv4LinkAdapter& ipv4_link_adapter,
        parp::IParpRoutePolicyProvider* parp_route_policy_provider = nullptr,
        std::span<const EthernetLikeRuntimeBinding> eth_like_runtimes = {},
        pool::Ipv4PoolManager* pool_manager = nullptr,
        dhcps::DhcpServerManager* dhcp_server_manager = nullptr,
        prf::system::ITaskHeartbeatSink* task_heartbeat_sink = nullptr,
        prf::system::TaskHealthTaskId task_id = prf::system::TaskHealthTaskId::Network
    );

    /// Runs networking task loop forever.
    ///
    /// The loop initializes lwIP, applies config revisions, forwards downlink
    /// traffic to lwIP input, and starts PPPoS exactly once when config becomes
    /// valid. This method never returns.
    [[noreturn]] void run();

    /// Test hook: returns true when constructor rejected runtime registry input.
    bool runtime_registry_invalid_for_test() const {
        return eth_like_runtime_overflow_;
    }

    /// Test hook: number of runtime bindings accepted by constructor.
    size_t runtime_binding_count_for_test() const {
        return eth_like_runtime_count_;
    }

    /// Test hook: returns stored interface name for accepted runtime binding.
    std::string_view runtime_binding_name_for_test(const size_t index) const {
        if (index >= eth_like_runtime_count_) {
            return {};
        }
        const auto& entry = eth_like_runtimes_[index];
        return std::string_view(entry.record.iface_name.data(), entry.record.iface_name_len);
    }

private:
    struct EthernetLikeRuntimeState final {
        EthernetLikeRuntimeRecord record{};
        Ipv4NetifConfig last_cfg{};
        bool last_cfg_initialized = false;
        bool cfg_apply_failed_logged = false;
        bool parp_bound = false;
        bool parp_bind_failed_logged = false;
    };

    INetworkConfigProvider& config_provider_;
    Ipv4LinkAdapter& ipv4_link_adapter_;
    parp::IParpRoutePolicyProvider* parp_route_policy_provider_ = nullptr;
    std::array<EthernetLikeRuntimeState, kMaxEthernetLikeInterfaces> eth_like_runtimes_{};
    size_t eth_like_runtime_count_ = 0u;
    bool eth_like_runtime_overflow_ = false;
    pool::Ipv4PoolManager* pool_manager_ = nullptr;
    dhcps::DhcpServerManager* dhcp_server_manager_ = nullptr;
    prf::system::ITaskHeartbeatSink* task_heartbeat_sink_ = nullptr;
    prf::system::TaskHealthTaskId task_id_ = prf::system::TaskHealthTaskId::Network;
};

}  // namespace prf::net
