#include "net/network_config_provider.hpp"

#include <array>
#include <string_view>
#include <utility>

namespace prf::net {

namespace {

bool section_client_identity(
    const prf::config::ConfigSectionView& view,
    pool::PoolClientIdentity* const out_client
) {
    const char* const section_name = view.section_name();
    if (section_name == nullptr || section_name[0] == '\0') {
        return false;
    }
    return pool::make_pool_client_identity(section_name, out_client);
}

bool snapshot_pool_allocation(
    pool::Ipv4PoolManager* const pool_manager,
    const std::string& pool_name,
    const prf::config::ConfigSectionView& section_view,
    const uint16_t ip_count,
    pool::PoolSnapshot* const pool_snapshot,
    pool::PoolAllocation* const allocation
) {
    if (pool_manager == nullptr || pool_snapshot == nullptr || allocation == nullptr || pool_name.empty()) {
        return false;
    }
    pool::PoolClientIdentity client{};
    if (!section_client_identity(section_view, &client)) {
        return false;
    }
    return pool_manager->acquire_committed_with_snapshot(pool_name, client, ip_count, UINT64_MAX, allocation, pool_snapshot);
}

}  // namespace

bool build_ppp_ipv4_config(
    const cfg::PppConfigSection* const ppp_config,
    pool::Ipv4PoolManager* const pool_manager,
    PppIpv4Config* const ppp_cfg
) {
    if (ppp_cfg == nullptr) {
        return false;
    }
    *ppp_cfg = PppIpv4Config{};
    if (ppp_config == nullptr || !ppp_config->valid()) {
        return true;
    }

    if (!ppp_config->get<cfg::PppEnabled>()) {
        return true;
    }

    if (cfg::effective_ppp_address_mode(*ppp_config) == cfg::Ipv4ConfigMode::FromPool) {
        pool::PoolSnapshot pool_snapshot{};
        pool::PoolAllocation allocation{};
        if (!snapshot_pool_allocation(pool_manager, ppp_config->get<cfg::PppPool>(), ppp_config->raw_view(), 2u, &pool_snapshot, &allocation)) {
            return true;
        }
        ppp_cfg->enabled = true;
        ppp_cfg->local_ip = allocation.ip_start;
        ppp_cfg->peer_ip = allocation.ip_start + 1u;
        ppp_cfg->dns_active = pool_snapshot.dns_active;
        ppp_cfg->dns_server = pool_snapshot.dns_server;
        return true;
    }

    const uint32_t local_ip = static_cast<uint32_t>(ppp_config->get<cfg::PppLocalIp>());
    const uint32_t peer_ip = static_cast<uint32_t>(ppp_config->get<cfg::PppPeerIp>());
    if (local_ip == 0u || peer_ip == 0u) {
        return true;
    }

    ppp_cfg->enabled = true;
    ppp_cfg->local_ip = local_ip;
    ppp_cfg->peer_ip = peer_ip;
    ppp_cfg->dns_active = ppp_config->get<cfg::PppDnsActive>();
    ppp_cfg->dns_server = static_cast<uint32_t>(ppp_config->get<cfg::PppDnsServer>());
    return true;
}

bool build_usb_ipv4_config(
    const cfg::UsbConfigSection* const usb_config,
    pool::Ipv4PoolManager* const pool_manager,
    Ipv4NetifConfig* const usb_cfg
) {
    if (usb_cfg == nullptr) {
        return false;
    }
    *usb_cfg = Ipv4NetifConfig{};
    if (usb_config == nullptr || !usb_config->valid()) {
        return true;
    }
    const cfg::Ipv4ConfigMode mode = cfg::effective_ipv4_mode(*usb_config);
    if (mode == cfg::Ipv4ConfigMode::FromPool || mode == cfg::Ipv4ConfigMode::Dhcp) {
        pool::PoolSnapshot pool_snapshot{};
        pool::PoolAllocation allocation{};
        if (!snapshot_pool_allocation(pool_manager, usb_config->get<cfg::UsbPool>(), usb_config->raw_view(), 1u, &pool_snapshot, &allocation)) {
            return true;
        }
        usb_cfg->valid = true;
        usb_cfg->revision = pool_snapshot.generation;
        usb_cfg->ip_start = allocation.ip_start;
        usb_cfg->subnet_mask = pool_snapshot.subnet_mask;
        usb_cfg->default_route = pool_snapshot.gateway;
        usb_cfg->default_route_active = pool_snapshot.gateway_active;
        usb_cfg->dns_value = pool_snapshot.dns_server;
        usb_cfg->dns_active = pool_snapshot.dns_active;
        usb_cfg->modem_ip = allocation.ip_start;
        return true;
    }
    if (mode != cfg::Ipv4ConfigMode::Static) {
        return true;
    }

    const uint32_t ip = static_cast<uint32_t>(usb_config->get<cfg::UsbIp>());
    const uint32_t subnet_mask = static_cast<uint32_t>(usb_config->get<cfg::UsbSubnetMask>());
    if (ip == 0u || subnet_mask == 0u) {
        return true;
    }

    usb_cfg->valid = true;
    usb_cfg->revision = 1u;
    usb_cfg->ip_start = ip;
    usb_cfg->subnet_mask = subnet_mask;
    usb_cfg->default_route = static_cast<uint32_t>(usb_config->get<cfg::UsbGateway>());
    usb_cfg->default_route_active = (usb_cfg->default_route != 0u && usb_cfg->default_route != 0xFFFFFFFFu);
    usb_cfg->dns_value = static_cast<uint32_t>(usb_config->get<cfg::UsbDnsServer>());
    usb_cfg->dns_active = usb_config->get<cfg::UsbDnsActive>();
    usb_cfg->modem_ip = ip;
    return true;
}

bool build_eth_ipv4_config(
    const cfg::EthConfigSection* const eth_config,
    pool::Ipv4PoolManager* const pool_manager,
    Ipv4NetifConfig* const eth_cfg
) {
    if (eth_cfg == nullptr) {
        return false;
    }
    *eth_cfg = Ipv4NetifConfig{};
    if (eth_config == nullptr || !eth_config->valid()) {
        return true;
    }

    const cfg::Ipv4ConfigMode mode = cfg::effective_ipv4_mode(*eth_config);
    if (mode == cfg::Ipv4ConfigMode::Dhcp) {
        pool::PoolSnapshot pool_snapshot{};
        pool::PoolAllocation allocation{};
        if (!snapshot_pool_allocation(pool_manager, eth_config->get<cfg::EthPool>(), eth_config->raw_view(), 1u, &pool_snapshot, &allocation)) {
            return true;
        }
        eth_cfg->valid = true;
        eth_cfg->revision = pool_snapshot.generation;
        eth_cfg->ip_start = allocation.ip_start;
        eth_cfg->subnet_mask = pool_snapshot.subnet_mask;
        eth_cfg->default_route = pool_snapshot.gateway;
        eth_cfg->default_route_active = pool_snapshot.gateway_active;
        eth_cfg->dns_value = pool_snapshot.dns_server;
        eth_cfg->dns_active = pool_snapshot.dns_active;
        eth_cfg->modem_ip = allocation.ip_start;
        return true;
    }
    if (mode != cfg::Ipv4ConfigMode::Static) {
        return true;
    }

    const uint32_t ip = static_cast<uint32_t>(eth_config->get<cfg::EthIp>());
    const uint32_t subnet_mask = static_cast<uint32_t>(eth_config->get<cfg::EthSubnetMask>());
    if (ip == 0u || subnet_mask == 0u) {
        return true;
    }

    eth_cfg->valid = true;
    eth_cfg->revision = 1u;
    eth_cfg->ip_start = ip;
    eth_cfg->subnet_mask = subnet_mask;
    eth_cfg->default_route = static_cast<uint32_t>(eth_config->get<cfg::EthGateway>());
    eth_cfg->default_route_active = (eth_cfg->default_route != 0u && eth_cfg->default_route != 0xFFFFFFFFu);
    eth_cfg->dns_value = static_cast<uint32_t>(eth_config->get<cfg::EthDnsServer>());
    eth_cfg->dns_active = eth_config->get<cfg::EthDnsActive>();
    eth_cfg->modem_ip = ip;
    return true;
}

void apply_default_route_policy(
    const cfg::RoutingConfigSection* const routing_config,
    Ipv4NetifConfig* const netif_cfg,
    const std::span<EthernetLikeConfigSnapshot> eth_like_cfgs,
    PppIpv4Config* const ppp_cfg
) {
    if (netif_cfg == nullptr || ppp_cfg == nullptr) {
        return;
    }

    netif_cfg->set_as_default_route = false;
    ppp_cfg->set_as_default_route = false;
    for (auto& entry : eth_like_cfgs) {
        entry.config.set_as_default_route = false;
    }

    const cfg::DefaultRoutePolicy policy =
        (routing_config != nullptr && routing_config->valid())
            ? cfg::effective_default_route_policy(*routing_config)
            : cfg::DefaultRoutePolicy{};

    if (policy.none) {
        return;
    }

    if (!policy.auto_select) {
        if (policy.interface_name == "np2") {
            if (netif_cfg->valid) {
                netif_cfg->set_as_default_route = true;
            }
            return;
        }
        if (policy.interface_name == "ppp1") {
            if (ppp_cfg->enabled) {
                ppp_cfg->set_as_default_route = true;
            }
            return;
        }
        for (auto& entry : eth_like_cfgs) {
            if (entry.iface_name == nullptr) {
                continue;
            }
            if (std::string_view(entry.iface_name) == policy.interface_name && entry.config.valid) {
                entry.config.set_as_default_route = true;
                return;
            }
        }
        return;
    }

    for (auto& entry : eth_like_cfgs) {
        if (entry.config.valid && entry.route_eligible) {
            entry.config.set_as_default_route = true;
            return;
        }
    }
    if (netif_cfg->valid) {
        netif_cfg->set_as_default_route = true;
        return;
    }
    if (ppp_cfg->enabled) {
        ppp_cfg->set_as_default_route = true;
    }
}

CombinedNetworkConfigProvider::CombinedNetworkConfigProvider(IPrimaryNetifConfigProvider& primary_provider)
    : primary_provider_(primary_provider) {}

bool CombinedNetworkConfigProvider::register_entry(
    const EthernetLikeKind kind,
    std::string iface_name,
    const cfg::UsbConfigSection* const usb_config,
    const cfg::EthConfigSection* const eth_config
) {
    if (iface_name.empty()) {
        return false;
    }

    for (auto& entry : eth_like_entries_) {
        if (!entry.used || entry.iface_name != iface_name) {
            continue;
        }
        entry.kind = kind;
        entry.usb_config = usb_config;
        entry.eth_config = eth_config;
        return true;
    }

    for (auto& entry : eth_like_entries_) {
        if (entry.used) {
            continue;
        }
        entry.used = true;
        entry.kind = kind;
        entry.iface_name = std::move(iface_name);
        entry.usb_config = usb_config;
        entry.eth_config = eth_config;
        return true;
    }
    return false;
}

bool CombinedNetworkConfigProvider::register_usb_config(std::string iface_name, const cfg::UsbConfigSection* const usb_config) {
    return register_entry(EthernetLikeKind::Usb, std::move(iface_name), usb_config, nullptr);
}

bool CombinedNetworkConfigProvider::register_eth_config(std::string iface_name, const cfg::EthConfigSection* const eth_config) {
    return register_entry(EthernetLikeKind::Eth, std::move(iface_name), nullptr, eth_config);
}

void CombinedNetworkConfigProvider::set_eth_config(const cfg::EthConfigSection* const eth_config) {
    (void)register_eth_config("et1", eth_config);
}

void CombinedNetworkConfigProvider::set_usb_config(const cfg::UsbConfigSection* const usb_config) {
    (void)register_usb_config("us0", usb_config);
}

void CombinedNetworkConfigProvider::set_ppp_config(const cfg::PppConfigSection* const ppp_config) {
    ppp_config_ = ppp_config;
}

void CombinedNetworkConfigProvider::set_routing_config(const cfg::RoutingConfigSection* const routing_config) {
    routing_config_ = routing_config;
}

void CombinedNetworkConfigProvider::set_pool_manager(pool::Ipv4PoolManager* const pool_manager) {
    pool_manager_ = pool_manager;
}

bool CombinedNetworkConfigProvider::snapshot_ipv4_config(
    Ipv4NetifConfig* const netif_cfg,
    const std::span<EthernetLikeConfigSnapshot> eth_like_cfgs,
    size_t* const out_eth_like_count,
    PppIpv4Config* const ppp_cfg
) {
    if (netif_cfg == nullptr || out_eth_like_count == nullptr || ppp_cfg == nullptr) {
        return false;
    }
    *out_eth_like_count = 0u;

    if (!primary_provider_.snapshot_primary_ipv4_config(netif_cfg)) {
        return false;
    }
    if (!build_ppp_ipv4_config(ppp_config_, pool_manager_, ppp_cfg)) {
        return false;
    }

    size_t write_index = 0u;
    for (const auto& entry : eth_like_entries_) {
        if (!entry.used) {
            continue;
        }
        if (write_index >= eth_like_cfgs.size()) {
            return false;
        }

        auto& out_entry = eth_like_cfgs[write_index];
        out_entry = EthernetLikeConfigSnapshot{};
        out_entry.iface_name = entry.iface_name.c_str();
        out_entry.route_eligible = true;

        bool build_ok = false;
        if (entry.kind == EthernetLikeKind::Usb) {
            build_ok = build_usb_ipv4_config(entry.usb_config, pool_manager_, &out_entry.config);
            if (entry.usb_config != nullptr && entry.usb_config->valid() &&
                cfg::effective_ipv4_mode(*entry.usb_config) == cfg::Ipv4ConfigMode::Dhcp) {
                // DHCP-mode USB is host-service addressing and should not win auto default route.
                out_entry.route_eligible = false;
            }
        } else {
            build_ok = build_eth_ipv4_config(entry.eth_config, pool_manager_, &out_entry.config);
        }
        if (!build_ok) {
            return false;
        }
        ++write_index;
    }

    apply_default_route_policy(
        routing_config_,
        netif_cfg,
        std::span<EthernetLikeConfigSnapshot>(eth_like_cfgs.data(), write_index),
        ppp_cfg
    );
    *out_eth_like_count = write_index;
    return true;
}

}  // namespace prf::net
