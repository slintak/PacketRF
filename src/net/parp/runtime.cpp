#include "net/parp/runtime.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <mutex>

#include "logger/logger.hpp"
#include "net/parp/arp_reply.hpp"
#include "net/parp/policy.hpp"

namespace prf::net::parp {

namespace {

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

const char* mode_text(const ParpMode mode) {
    return (mode == ParpMode::Proxy) ? "proxy" : "standard";
}

const char* match_text(const ParpMatch match) {
    return (match == ParpMatch::OutOfRange) ? "out-of-range" : "in-range";
}

const char* pool_ip_class_text(const pool::PoolIpClass value) {
    switch (value) {
        case pool::PoolIpClass::InRange:
            return "in-range";
        case pool::PoolIpClass::InSubnetOutOfRange:
            return "in-subnet-out-of-range";
        case pool::PoolIpClass::OutsideSubnet:
        default:
            return "outside-subnet";
    }
}

std::span<const char* const> known_span(const std::array<const char*, 8>& names, const size_t count) {
    const size_t capped = std::min(count, names.size());
    return std::span<const char* const>(names.data(), capped);
}

}  // namespace

bool InterfaceParpRuntime::bind_eth_config(
    std::string iface_name,
    const cfg::EthConfigSection* const config,
    pool::Ipv4PoolManager* const pool_manager,
    const eth::IEthNetifStatsSource* const stats_source,
    const std::span<const char* const> known_interfaces
) {
    if (config == nullptr || pool_manager == nullptr || iface_name.empty()) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    config_kind_ = ConfigKind::Eth;
    iface_name_ = std::move(iface_name);
    eth_config_ = config;
    usb_config_ = nullptr;
    pool_manager_ = pool_manager;
    stats_source_ = stats_source;
    known_interface_count_ = std::min(known_interfaces.size(), known_interfaces_.size());
    for (size_t i = 0; i < known_interface_count_; ++i) {
        known_interfaces_[i] = known_interfaces[i];
    }
    status_ = ParpStatusSnapshot{};
    return true;
}

bool InterfaceParpRuntime::bind_usb_config(
    std::string iface_name,
    const cfg::UsbConfigSection* const config,
    pool::Ipv4PoolManager* const pool_manager,
    const eth::IEthNetifStatsSource* const stats_source,
    const std::span<const char* const> known_interfaces
) {
    if (config == nullptr || pool_manager == nullptr || iface_name.empty()) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    config_kind_ = ConfigKind::Usb;
    iface_name_ = std::move(iface_name);
    eth_config_ = nullptr;
    usb_config_ = config;
    pool_manager_ = pool_manager;
    stats_source_ = stats_source;
    known_interface_count_ = std::min(known_interfaces.size(), known_interfaces_.size());
    for (size_t i = 0; i < known_interface_count_; ++i) {
        known_interfaces_[i] = known_interfaces[i];
    }
    status_ = ParpStatusSnapshot{};
    return true;
}

eth::ArpIngressHandlerResult InterfaceParpRuntime::on_arp_request(const eth::ArpIngressContext& context) {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    status_.requests_seen += 1u;

    ParpConfig config{};
    if (!load_config(&config)) {
        status_.valid = false;
        status_.invalid_config_events += 1u;
        status_.replies_suppressed += 1u;
        PRF_LOG_WARNING("parp[%s]: config parse invalid, pass", iface_name_.c_str());
        return eth::ArpIngressHandlerResult::PassToLwip;
    }
    update_status_base(config, nullptr, true);
    if (config.mode != ParpMode::Proxy) {
        return eth::ArpIngressHandlerResult::PassToLwip;
    }
    if (!parp_config_is_structurally_valid(config, iface_name_, known_span(known_interfaces_, known_interface_count_))) {
        status_.valid = false;
        status_.invalid_config_events += 1u;
        status_.replies_suppressed += 1u;
        PRF_LOG_WARNING("parp[%s]: config structural invalid, pass", iface_name_.c_str());
        return eth::ArpIngressHandlerResult::PassToLwip;
    }

    pool::PoolSnapshot pool_snapshot{};
    if (pool_manager_ == nullptr || !pool_manager_->snapshot_pool(config.pool, &pool_snapshot) || !pool_snapshot.valid) {
        status_.valid = false;
        status_.invalid_config_events += 1u;
        status_.replies_suppressed += 1u;
        PRF_LOG_WARNING("parp[%s]: pool '%s' invalid, pass", iface_name_.c_str(), config.pool.c_str());
        return eth::ArpIngressHandlerResult::PassToLwip;
    }
    update_status_base(config, &pool_snapshot, true);

    const uint32_t ingress_ip = ingress_ip_or_zero();
    if (!parp_target_ip_guardrail_ok(context.event.target_ip, ingress_ip, pool_snapshot)) {
        status_.replies_suppressed += 1u;
        PRF_LOG_INFO(
            "parp[%s]: guardrail reject target=%lu",
            iface_name_.c_str(),
            static_cast<unsigned long>(context.event.target_ip)
        );
        return eth::ArpIngressHandlerResult::PassToLwip;
    }

    const pool::PoolIpClass ip_class = pool::classify_ip_against_pool(pool_snapshot, context.event.target_ip);
    if (match_parp_policy(config.match, ip_class) != ParpDecision::Match) {
        status_.replies_suppressed += 1u;
        PRF_LOG_INFO(
            "parp[%s]: no-match target=%s class=%s mode=%s",
            iface_name_.c_str(),
            format_ipv4(context.event.target_ip).c_str(),
            pool_ip_class_text(ip_class),
            match_text(config.match)
        );
        return eth::ArpIngressHandlerResult::PassToLwip;
    }
    status_.match_hits += 1u;

    std::array<uint8_t, 6> ingress_mac{};
    if (context.ingress_mac == nullptr) {
        status_.replies_suppressed += 1u;
        return eth::ArpIngressHandlerResult::PassToLwip;
    }
    std::copy_n(context.ingress_mac, ingress_mac.size(), ingress_mac.begin());

    std::array<uint8_t, kArpEthernetIpv4FrameBytes> reply{};
    if (!build_arp_reply_frame(context.event, ingress_mac, &reply) ||
        context.emit_tx_frame == nullptr ||
        !context.emit_tx_frame(context.emit_tx_frame_user_ctx, reply.data(), reply.size())) {
        status_.replies_suppressed += 1u;
        PRF_LOG_INFO("parp[%s]: reply tx failed target=%s",
            iface_name_.c_str(),
            format_ipv4(context.event.target_ip).c_str()
        );
        return eth::ArpIngressHandlerResult::PassToLwip;
    }

    status_.replies_sent += 1u;
    PRF_LOG_INFO("parp[%s]: replied for target=%s",
        iface_name_.c_str(),
        format_ipv4(context.event.target_ip).c_str()
    );
    return eth::ArpIngressHandlerResult::Consumed;
}

bool InterfaceParpRuntime::status_snapshot(ParpStatusSnapshot* const out) const {
    if (out == nullptr) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    *out = status_;
    return true;
}

bool InterfaceParpRuntime::load_config(ParpConfig* const out) const {
    if (out == nullptr) {
        return false;
    }
    if (config_kind_ == ConfigKind::Eth && eth_config_ != nullptr) {
        const auto parsed = parse_parp_config(*eth_config_);
        if (!parsed.has_value()) {
            return false;
        }
        *out = *parsed;
        return true;
    }
    if (config_kind_ == ConfigKind::Usb && usb_config_ != nullptr) {
        const auto parsed = parse_parp_config(*usb_config_);
        if (!parsed.has_value()) {
            return false;
        }
        *out = *parsed;
        return true;
    }
    return false;
}

void InterfaceParpRuntime::update_status_base(
    const ParpConfig& config,
    const pool::PoolSnapshot* const snapshot,
    const bool valid
) {
    status_.enabled = (config.mode == ParpMode::Proxy);
    status_.valid = valid;
    status_.mode = mode_text(config.mode);
    status_.match = match_text(config.match);
    status_.pool = config.pool;
    status_.target_interface = config.target_interface;
    status_.subnet_ip = (snapshot != nullptr) ? (snapshot->ip_start & snapshot->subnet_mask) : 0u;
    status_.subnet_mask = (snapshot != nullptr) ? snapshot->subnet_mask : 0u;
}

uint32_t InterfaceParpRuntime::ingress_ip_or_zero() const {
    if (stats_source_ == nullptr) {
        return 0u;
    }
    eth::EthNetifStatusSnapshot status{};
    if (!stats_source_->status_snapshot(&status)) {
        return 0u;
    }
    return status.ip;
}

}  // namespace prf::net::parp
