#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>

#include "config/spin_mutex.hpp"
#include "net/eth/interface_stats_provider.hpp"
#include "net/eth/netif.hpp"
#include "net/interface_config.hpp"
#include "net/parp/config.hpp"
#include "net/parp/status.hpp"
#include "net/pool/pool_manager.hpp"

namespace prf::net::parp {

/// Per-interface PARP runtime bound to one Ethernet-like ingress interface.
///
/// The runtime is transport-agnostic and consumes only generic net/pool APIs.
class InterfaceParpRuntime final
    : public eth::IArpIngressHandler
    , public IParpStatusSource {
public:
    InterfaceParpRuntime() = default;

    bool bind_eth_config(
        std::string iface_name,
        const cfg::EthConfigSection* config,
        pool::Ipv4PoolManager* pool_manager,
        const eth::IEthNetifStatsSource* stats_source,
        std::span<const char* const> known_interfaces
    );
    bool bind_usb_config(
        std::string iface_name,
        const cfg::UsbConfigSection* config,
        pool::Ipv4PoolManager* pool_manager,
        const eth::IEthNetifStatsSource* stats_source,
        std::span<const char* const> known_interfaces
    );

    eth::ArpIngressHandlerResult on_arp_request(const eth::ArpIngressContext& context) override;
    bool status_snapshot(ParpStatusSnapshot* out) const override;

private:
    enum class ConfigKind : uint8_t {
        None = 0u,
        Eth,
        Usb,
    };

    bool load_config(ParpConfig* out) const;
    void update_status_base(const ParpConfig& config, const pool::PoolSnapshot* snapshot, bool valid);
    uint32_t ingress_ip_or_zero() const;

    mutable prf::config::SpinMutex mutex_{};
    ConfigKind config_kind_ = ConfigKind::None;
    std::string iface_name_{};
    const cfg::EthConfigSection* eth_config_ = nullptr;
    const cfg::UsbConfigSection* usb_config_ = nullptr;
    pool::Ipv4PoolManager* pool_manager_ = nullptr;
    const eth::IEthNetifStatsSource* stats_source_ = nullptr;
    std::array<const char*, 8> known_interfaces_{};
    size_t known_interface_count_ = 0u;
    ParpStatusSnapshot status_{};
};

}  // namespace prf::net::parp
