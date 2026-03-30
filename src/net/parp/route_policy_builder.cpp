#include "net/parp/route_policy_builder.hpp"

#include <utility>

#include "net/parp/config.hpp"
#include "net/parp/policy.hpp"

namespace prf::net::parp {

bool ParpRoutePolicyBuilder::register_entry(
    const EthernetLikeKind kind,
    std::string iface_name,
    const cfg::UsbConfigSection* const usb_config,
    const cfg::EthConfigSection* const eth_config
) {
    if (iface_name.empty()) {
        return false;
    }
    for (auto& entry : entries_) {
        if (!entry.used) {
            entry.used = true;
            entry.kind = kind;
            entry.iface_name = std::move(iface_name);
            entry.usb_config = usb_config;
            entry.eth_config = eth_config;
            return true;
        }
        if (entry.iface_name == iface_name) {
            entry.kind = kind;
            entry.usb_config = usb_config;
            entry.eth_config = eth_config;
            return true;
        }
    }
    return false;
}

bool ParpRoutePolicyBuilder::register_usb_config(std::string iface_name, const cfg::UsbConfigSection* const usb_config) {
    return register_entry(EthernetLikeKind::Usb, std::move(iface_name), usb_config, nullptr);
}

bool ParpRoutePolicyBuilder::register_eth_config(std::string iface_name, const cfg::EthConfigSection* const eth_config) {
    return register_entry(EthernetLikeKind::Eth, std::move(iface_name), nullptr, eth_config);
}

void ParpRoutePolicyBuilder::set_usb_config(const cfg::UsbConfigSection* const usb_config) {
    (void)register_usb_config("us0", usb_config);
}

void ParpRoutePolicyBuilder::set_eth_config(const cfg::EthConfigSection* const eth_config) {
    (void)register_eth_config("et1", eth_config);
}

void ParpRoutePolicyBuilder::set_pool_manager(pool::Ipv4PoolManager* const pool_manager) {
    pool_manager_ = pool_manager;
}

void ParpRoutePolicyBuilder::build_known_interfaces(
    std::array<const char*, kMaxEthernetLikeConfigs + 2u>* const out_names,
    size_t* const out_count
) const {
    if (out_names == nullptr || out_count == nullptr) {
        return;
    }
    *out_names = {};
    *out_count = 0u;
    (*out_names)[(*out_count)++] = "np2";
    (*out_names)[(*out_count)++] = "ppp1";
    for (const auto& entry : entries_) {
        if (!entry.used || entry.iface_name.empty()) {
            continue;
        }
        if (*out_count >= out_names->size()) {
            break;
        }
        (*out_names)[(*out_count)++] = entry.iface_name.c_str();
    }
}

bool ParpRoutePolicyBuilder::bind_runtime(
    const std::string_view iface_name,
    eth::EthNetifRuntime* const runtime,
    pool::Ipv4PoolManager* const pool_manager
) {
#if NET_ENABLE_LWIP
    if (runtime == nullptr || pool_manager == nullptr || iface_name.empty()) {
        return false;
    }

    std::array<const char*, kMaxEthernetLikeConfigs + 2u> known_interfaces{};
    size_t known_count = 0u;
    build_known_interfaces(&known_interfaces, &known_count);

    for (const auto& entry : entries_) {
        if (!entry.used || entry.iface_name != iface_name) {
            continue;
        }
        if (entry.kind == EthernetLikeKind::Usb) {
            return runtime->bind_parp_usb_config(
                entry.usb_config,
                pool_manager,
                std::span<const char* const>(known_interfaces.data(), known_count)
            );
        }
        return runtime->bind_parp_eth_config(
            entry.eth_config,
            pool_manager,
            std::span<const char* const>(known_interfaces.data(), known_count)
        );
    }
    return false;
#else
    (void)iface_name;
    (void)runtime;
    (void)pool_manager;
    return false;
#endif
}

bool ParpRoutePolicyBuilder::build_route_policy_snapshot(ParpRoutePolicySnapshot* const out) {
    if (out == nullptr) {
        return false;
    }
    *out = ParpRoutePolicySnapshot{};

    std::array<const char*, kMaxEthernetLikeConfigs + 2u> known_interfaces{};
    size_t known_count = 0u;
    build_known_interfaces(&known_interfaces, &known_count);

    bool relevant_seen = false;
    size_t write_index = 0u;
    for (const auto& entry : entries_) {
        if (!entry.used || entry.iface_name.empty()) {
            continue;
        }

        std::optional<ParpConfig> cfg{};
        if (entry.kind == EthernetLikeKind::Usb) {
            if (entry.usb_config == nullptr) {
                continue;
            }
            cfg = parse_parp_config(*entry.usb_config);
        } else {
            if (entry.eth_config == nullptr) {
                continue;
            }
            cfg = parse_parp_config(*entry.eth_config);
        }

        if (!cfg.has_value()) {
            out->state = ParpRoutePolicySnapshot::State::Invalid;
            out->invalid_reason = ParpRoutePolicyInvalidReason::ConfigParseFailed;
            return true;
        }
        if (cfg->mode != ParpMode::Proxy || cfg->match != ParpMatch::OutOfRange) {
            continue;
        }

        relevant_seen = true;
        if (!parp_config_is_structurally_valid(
                *cfg,
                entry.iface_name,
                std::span<const char* const>(known_interfaces.data(), known_count)
            )) {
            out->state = ParpRoutePolicySnapshot::State::Invalid;
            out->invalid_reason = ParpRoutePolicyInvalidReason::StructuralConfigInvalid;
            return true;
        }
        if (pool_manager_ == nullptr) {
            out->state = ParpRoutePolicySnapshot::State::Invalid;
            out->invalid_reason = ParpRoutePolicyInvalidReason::PoolManagerMissing;
            return true;
        }

        pool::PoolSnapshot pool_snapshot{};
        if (!pool_manager_->snapshot_pool(cfg->pool, &pool_snapshot)) {
            out->state = ParpRoutePolicySnapshot::State::Invalid;
            out->invalid_reason = ParpRoutePolicyInvalidReason::PoolSnapshotUnavailable;
            return true;
        }
        if (write_index >= out->rules.size()) {
            out->state = ParpRoutePolicySnapshot::State::Invalid;
            out->invalid_reason = ParpRoutePolicyInvalidReason::RuleCapacityExceeded;
            return true;
        }

        ParpRouteRule rule{};
        if (!encode_netif_name(entry.iface_name, &rule.ingress_interface) ||
            !encode_netif_name(cfg->target_interface, &rule.target_interface)) {
            out->state = ParpRoutePolicySnapshot::State::Invalid;
            out->invalid_reason = ParpRoutePolicyInvalidReason::NetifNameEncodingFailed;
            return true;
        }
        rule.mode = cfg->mode;
        rule.match = cfg->match;
        rule.enabled = true;
        rule.valid = true;
        rule.pool_snapshot = pool_snapshot;
        out->rules[write_index++] = rule;
    }

    out->rule_count = write_index;
    out->state = (relevant_seen && write_index > 0u) ? ParpRoutePolicySnapshot::State::Ready : ParpRoutePolicySnapshot::State::Empty;
    return true;
}

}  // namespace prf::net::parp
