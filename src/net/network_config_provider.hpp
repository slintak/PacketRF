#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <span>

#include "net/interface_config.hpp"
#include "net/lwip/runtime.hpp"
#include "net/pool/pool_manager.hpp"
#include "net/network_task_runner.hpp"
#include "net/routing_config.hpp"

namespace prf::net {

bool build_ppp_ipv4_config(
    const cfg::PppConfigSection* ppp_config,
    pool::Ipv4PoolManager* pool_manager,
    PppIpv4Config* ppp_cfg
);
bool build_usb_ipv4_config(
    const cfg::UsbConfigSection* usb_config,
    pool::Ipv4PoolManager* pool_manager,
    Ipv4NetifConfig* usb_cfg
);
bool build_eth_ipv4_config(
    const cfg::EthConfigSection* eth_config,
    pool::Ipv4PoolManager* pool_manager,
    Ipv4NetifConfig* eth_cfg
);
/**
 * \brief Applies default-route selection policy to current interface snapshots.
 *
 * In `auto` mode, route candidates are evaluated in this order:
 * 1. first valid route-eligible Ethernet-like snapshot in registration order,
 * 2. primary routed netif (`npX`),
 * 3. PPP interface.
 */
void apply_default_route_policy(
    const cfg::RoutingConfigSection* routing_config,
    Ipv4NetifConfig* netif_cfg,
    std::span<EthernetLikeConfigSnapshot> eth_like_cfgs,
    PppIpv4Config* ppp_cfg
);

/// Combines the primary routed interface snapshot with optional host-side service interfaces.
class CombinedNetworkConfigProvider final : public INetworkConfigProvider {
public:
    static constexpr size_t kMaxEthernetLikeConfigs = 4u;

    explicit CombinedNetworkConfigProvider(IPrimaryNetifConfigProvider& primary_provider);

    /// Registers USB config section under caller-specified interface name.
    bool register_usb_config(std::string iface_name, const cfg::UsbConfigSection* usb_config);
    /// Registers Ethernet config section under caller-specified interface name.
    bool register_eth_config(std::string iface_name, const cfg::EthConfigSection* eth_config);

    void set_eth_config(const cfg::EthConfigSection* eth_config);
    void set_usb_config(const cfg::UsbConfigSection* usb_config);
    void set_ppp_config(const cfg::PppConfigSection* ppp_config);
    void set_routing_config(const cfg::RoutingConfigSection* routing_config);
    void set_pool_manager(pool::Ipv4PoolManager* pool_manager);

    bool snapshot_ipv4_config(
        Ipv4NetifConfig* netif_cfg,
        std::span<EthernetLikeConfigSnapshot> eth_like_cfgs,
        size_t* out_eth_like_count,
        PppIpv4Config* ppp_cfg
    ) override;

private:
    enum class EthernetLikeKind : uint8_t {
        Usb = 0u,
        Eth,
    };

    struct EthernetLikeConfigEntry final {
        bool used = false;
        EthernetLikeKind kind = EthernetLikeKind::Eth;
        std::string iface_name{};
        const cfg::UsbConfigSection* usb_config = nullptr;
        const cfg::EthConfigSection* eth_config = nullptr;
    };

    bool register_entry(
        EthernetLikeKind kind,
        std::string iface_name,
        const cfg::UsbConfigSection* usb_config,
        const cfg::EthConfigSection* eth_config
    );

    IPrimaryNetifConfigProvider& primary_provider_;
    std::array<EthernetLikeConfigEntry, kMaxEthernetLikeConfigs> eth_like_entries_{};
    const cfg::PppConfigSection* ppp_config_ = nullptr;
    const cfg::RoutingConfigSection* routing_config_ = nullptr;
    pool::Ipv4PoolManager* pool_manager_ = nullptr;
};

}  // namespace prf::net
