#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "net/dhcps/dhcp_server.hpp"
#include "net/eth/netif.hpp"
#include "net/interface_config.hpp"

namespace prf::net::eth {

/**
 * \brief Read-only source of current lwIP binding snapshot for one interface.
 */
class IEthBindingSnapshotSource {
public:
    virtual ~IEthBindingSnapshotSource() = default;
    /// Captures current lwIP binding snapshot for one runtime instance.
    virtual bool binding_snapshot(EthNetifBindingSnapshot* out) const = 0;
};

/**
 * \brief Adapter exposing \ref EthNetifRuntime binding snapshot through
 * \ref IEthBindingSnapshotSource.
 */
class EthRuntimeBindingSource final : public IEthBindingSnapshotSource {
public:
    /// Wraps one `EthNetifRuntime` instance as snapshot source.
    explicit EthRuntimeBindingSource(const EthNetifRuntime& runtime) : runtime_(runtime) {}

    /// Delegates snapshot capture to wrapped runtime instance.
    bool binding_snapshot(EthNetifBindingSnapshot* out) const override {
        return runtime_.binding_snapshot(out);
    }

private:
    const EthNetifRuntime& runtime_;
};

/**
 * \brief Generic registry-backed DHCP binding provider for Ethernet-like runtimes.
 *
 * Scenarios register interface/runtime pairs (for example `us0`, `et1`) and
 * DHCP server can then resolve them by interface name through one uniform path.
 */
class DhcpBindingRegistry final : public prf::net::dhcps::IDhcpInterfaceBindingProvider {
public:
    using ModeEnabledFn = bool (*)(const void* config);

    /// Registers one Ethernet-like runtime binding using type-erased mode predicate.
    bool register_interface(
        std::string_view iface_name,
        const void* config,
        ModeEnabledFn mode_enabled_fn,
        const IEthBindingSnapshotSource* source
    );

    /// Registers one typed interface config/runtime pair.
    template <typename ConfigSectionT>
    bool register_interface(
        std::string_view iface_name,
        const ConfigSectionT* config,
        const IEthBindingSnapshotSource* source
    ) {
        return register_interface(iface_name, config, &config_mode_enabled<ConfigSectionT>, source);
    }

    /// Registers or updates a USB Ethernet-like runtime binding.
    bool register_usb(
        std::string_view iface_name,
        const prf::net::cfg::UsbConfigSection* config,
        const IEthBindingSnapshotSource* source
    );

    /// Registers or updates an Ethernet runtime binding.
    bool register_eth(
        std::string_view iface_name,
        const prf::net::cfg::EthConfigSection* config,
        const IEthBindingSnapshotSource* source
    );

    /**
     * \brief Resolves one interface binding by name for DHCP server runtime.
     *
     * Returns `true` when lookup itself succeeds, including case where
     * interface is unknown or currently not bindable (`out->valid=false`).
     */
    bool snapshot_bound_interface(std::string_view iface_name, prf::net::dhcps::BoundDhcpInterface* out) override;

private:
    static constexpr size_t kMaxIfaceNameBytes = 16u;

    enum class InterfaceKind : uint8_t {
        Usb = 0u,
        Eth,
    };

    struct Entry final {
        bool used = false;
        InterfaceKind kind = InterfaceKind::Eth;
        std::array<char, kMaxIfaceNameBytes> iface_name{};
        size_t iface_name_len = 0u;
        const void* config = nullptr;
        ModeEnabledFn mode_enabled_fn = nullptr;
        const IEthBindingSnapshotSource* source = nullptr;
    };

    template <typename ConfigSectionT>
    static bool config_mode_enabled(const void* config) {
        const auto* typed = static_cast<const ConfigSectionT*>(config);
        if (typed == nullptr || !typed->valid()) {
            return false;
        }
        return prf::net::cfg::effective_ipv4_mode(*typed) != prf::net::cfg::Ipv4ConfigMode::Disabled;
    }

    static bool interface_mode_enabled(const Entry& entry);
    static std::string_view iface_name_view(const Entry& entry);
    bool register_entry(
        InterfaceKind kind,
        std::string_view iface_name,
        const void* config,
        ModeEnabledFn mode_enabled_fn,
        const IEthBindingSnapshotSource* source
    );

    std::array<Entry, 4> entries_{};
};

}  // namespace prf::net::eth
