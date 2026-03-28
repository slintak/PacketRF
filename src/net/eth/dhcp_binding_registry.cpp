#include "net/eth/dhcp_binding_registry.hpp"

#include <algorithm>

namespace prf::net::eth {

bool DhcpBindingRegistry::register_usb(
    const std::string_view iface_name,
    const prf::net::cfg::UsbConfigSection* const config,
    const IEthBindingSnapshotSource* const source
) {
    return register_entry(InterfaceKind::Usb, iface_name, config, &config_mode_enabled<prf::net::cfg::UsbConfigSection>, source);
}

bool DhcpBindingRegistry::register_eth(
    const std::string_view iface_name,
    const prf::net::cfg::EthConfigSection* const config,
    const IEthBindingSnapshotSource* const source
) {
    return register_entry(InterfaceKind::Eth, iface_name, config, &config_mode_enabled<prf::net::cfg::EthConfigSection>, source);
}

bool DhcpBindingRegistry::register_interface(
    const std::string_view iface_name,
    const void* const config,
    const ModeEnabledFn mode_enabled_fn,
    const IEthBindingSnapshotSource* const source
) {
    return register_entry(InterfaceKind::Eth, iface_name, config, mode_enabled_fn, source);
}

bool DhcpBindingRegistry::register_entry(
    const InterfaceKind kind,
    const std::string_view iface_name,
    const void* const config,
    const ModeEnabledFn mode_enabled_fn,
    const IEthBindingSnapshotSource* const source
) {
    if (iface_name.empty() || iface_name.size() >= kMaxIfaceNameBytes || mode_enabled_fn == nullptr) {
        return false;
    }

    for (auto& entry : entries_) {
        if (!entry.used || iface_name_view(entry) != iface_name) {
            continue;
        }
        entry.kind = kind;
        entry.config = config;
        entry.mode_enabled_fn = mode_enabled_fn;
        entry.source = source;
        return true;
    }

    for (auto& entry : entries_) {
        if (entry.used) {
            continue;
        }
        entry.used = true;
        entry.kind = kind;
        std::fill(entry.iface_name.begin(), entry.iface_name.end(), '\0');
        std::copy(iface_name.begin(), iface_name.end(), entry.iface_name.begin());
        entry.iface_name_len = iface_name.size();
        entry.config = config;
        entry.mode_enabled_fn = mode_enabled_fn;
        entry.source = source;
        return true;
    }

    return false;
}

bool DhcpBindingRegistry::interface_mode_enabled(const Entry& entry) {
    if (entry.config == nullptr || entry.mode_enabled_fn == nullptr) {
        return false;
    }
    return entry.mode_enabled_fn(entry.config);
}

std::string_view DhcpBindingRegistry::iface_name_view(const Entry& entry) {
    return std::string_view(entry.iface_name.data(), entry.iface_name_len);
}

bool DhcpBindingRegistry::snapshot_bound_interface(
    const std::string_view iface_name,
    prf::net::dhcps::BoundDhcpInterface* const out
) {
    if (out == nullptr) {
        return false;
    }
    *out = {};

    const Entry* match = nullptr;
    for (const auto& entry : entries_) {
        if (entry.used && iface_name_view(entry) == iface_name) {
            match = &entry;
            break;
        }
    }
    if (match == nullptr) {
        return true;
    }

    out->name = iface_name_view(*match);
    if (!interface_mode_enabled(*match) || match->source == nullptr) {
        return true;
    }

    EthNetifBindingSnapshot snapshot{};
    if (!match->source->binding_snapshot(&snapshot)) {
        return false;
    }

    out->valid = snapshot.valid && snapshot.ip != 0u && snapshot.lwip_netif != nullptr;
    out->lwip_netif = snapshot.lwip_netif;
    out->ipv4 = snapshot.ip;
    out->subnet_mask = snapshot.subnet_mask;
    out->link_up = snapshot.link_up;
    out->revision = snapshot.revision;
    return true;
}

}  // namespace prf::net::eth
