#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "net/eth/netif.hpp"
#include "net/interface_config.hpp"
#include "net/parp/resolver.hpp"
#include "net/pool/pool_manager.hpp"

namespace prf::net::parp {

/// PARP-owned provider for runtime binding and startup route-policy snapshot build.
class IParpRoutePolicyProvider {
public:
    virtual ~IParpRoutePolicyProvider() = default;

    /// Binds PARP runtime for one Ethernet-like interface when config is present.
    virtual bool bind_runtime(
        std::string_view iface_name,
        eth::EthNetifRuntime* runtime,
        pool::Ipv4PoolManager* pool_manager
    ) = 0;

    /// Builds immutable PARP route-policy snapshot used by lwIP route hook.
    virtual bool build_route_policy_snapshot(ParpRoutePolicySnapshot* out) = 0;
};

/// PARP-owned registry of interface config sections used by runtime and route hook.
class ParpRoutePolicyBuilder final : public IParpRoutePolicyProvider {
public:
    static constexpr size_t kMaxEthernetLikeConfigs = 4u;

    bool register_usb_config(std::string iface_name, const cfg::UsbConfigSection* usb_config);
    bool register_eth_config(std::string iface_name, const cfg::EthConfigSection* eth_config);
    void set_usb_config(const cfg::UsbConfigSection* usb_config);
    void set_eth_config(const cfg::EthConfigSection* eth_config);
    void set_pool_manager(pool::Ipv4PoolManager* pool_manager);

    bool bind_runtime(
        std::string_view iface_name,
        eth::EthNetifRuntime* runtime,
        pool::Ipv4PoolManager* pool_manager
    ) override;

    bool build_route_policy_snapshot(ParpRoutePolicySnapshot* out) override;

private:
    enum class EthernetLikeKind : uint8_t {
        Usb = 0u,
        Eth,
    };

    struct Entry final {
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

    void build_known_interfaces(std::array<const char*, kMaxEthernetLikeConfigs + 2u>* out_names, size_t* out_count) const;

    std::array<Entry, kMaxEthernetLikeConfigs> entries_{};
    pool::Ipv4PoolManager* pool_manager_ = nullptr;
};

}  // namespace prf::net::parp
