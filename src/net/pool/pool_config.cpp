#include "net/pool/pool_config.hpp"

#include <limits>
#include <string>

namespace {

constexpr uint64_t kMaxPoolAllocations = 128u;

bool mask_is_contiguous(const uint32_t mask) {
    if (mask == 0u) {
        return false;
    }
    const uint32_t inverted = ~mask;
    return (inverted & (inverted + 1u)) == 0u;
}

bool range_within_same_subnet(const uint32_t ip_start, const uint32_t ip_size, const uint32_t subnet_mask) {
    if (ip_start == 0u || ip_size == 0u || subnet_mask == 0u || !mask_is_contiguous(subnet_mask)) {
        return false;
    }
    const uint64_t end_u64 = static_cast<uint64_t>(ip_start) + static_cast<uint64_t>(ip_size) - 1u;
    if (end_u64 > std::numeric_limits<uint32_t>::max()) {
        return false;
    }
    const uint32_t ip_end = static_cast<uint32_t>(end_u64);
    return (ip_start & subnet_mask) == (ip_end & subnet_mask);
}

bool optional_ip_matches_subnet(const bool active, const uint32_t value, const uint32_t subnet_base, const uint32_t subnet_mask) {
    if (!active) {
        return true;
    }
    return value != 0u && (value & subnet_mask) == subnet_base;
}

}  // namespace

namespace prf::net::pool::cfg::validators {

bool pool_type(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string raw{};
    if (!value->as_string(&raw)) {
        return false;
    }
    return raw == "static" || raw == "dynamic";
}

bool max_allocations(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    uint64_t raw = 0u;
    if (!value->as_uint64(&raw)) {
        return false;
    }
    return raw >= 1u && raw <= kMaxPoolAllocations;
}

}  // namespace prf::net::pool::cfg::validators

namespace prf::net::pool::cfg {

PoolSectionDefaults pool_section_defaults(const std::string_view section_name) {
    if (section_name == "pool1") {
        PoolSectionDefaults defaults{};
        defaults.enabled = true;
        defaults.type = "dynamic";
        defaults.source_interface = "np2";
        return defaults;
    }
    if (section_name == "pool2") {
        PoolSectionDefaults defaults{};
        defaults.enabled = true;
        defaults.type = "static";
        defaults.ip_start = PRF_IPV4_U32(192u, 168u, 42u, 1u);
        defaults.ip_size = 14u;
        defaults.subnet_mask = PRF_IPV4_U32(255u, 255u, 255u, 240u);
        defaults.gateway_active = true;
        defaults.gateway = PRF_IPV4_U32(192u, 168u, 42u, 1u);
        defaults.dns_active = false;
        defaults.dns_server = 0u;
        return defaults;
    }
    if (section_name == "pool3") {
        PoolSectionDefaults defaults{};
        defaults.enabled = true;
        defaults.type = "static";
        defaults.ip_start = PRF_IPV4_U32(192u, 168u, 43u, 31u);
        defaults.ip_size = 225u;
        defaults.subnet_mask = PRF_IPV4_U32(255u, 255u, 255u, 0u);
        defaults.gateway_active = true;
        defaults.gateway = PRF_IPV4_U32(192u, 168u, 43u, 1u);
        defaults.dns_active = false;
        defaults.dns_server = PRF_IPV4_U32(0u, 0u, 0u, 0u);
        return defaults;
    }
    return PoolSectionDefaults{};
}

std::optional<Ipv4PoolStaticConfig> parse_pool_config(const PoolConfigSection& section) {
    if (!section.valid()) {
        return std::nullopt;
    }

    Ipv4PoolStaticConfig config{};
    config.enabled = section.get<PoolEnabled>();
    config.type = (section.get<PoolTypeKey>() == "dynamic") ? PoolType::Dynamic : PoolType::Static;
    config.source_interface = section.get<PoolSourceInterface>();
    config.ip_start = static_cast<uint32_t>(section.get<PoolIpStart>());
    config.ip_size = static_cast<uint32_t>(section.get<PoolIpSize>());
    config.subnet_mask = static_cast<uint32_t>(section.get<PoolSubnetMask>());
    config.gateway_active = section.get<PoolGatewayActive>();
    config.gateway = static_cast<uint32_t>(section.get<PoolGateway>());
    config.dns_active = section.get<PoolDnsActive>();
    config.dns_server = static_cast<uint32_t>(section.get<PoolDnsServer>());
    config.max_allocations = static_cast<uint16_t>(section.get<PoolMaxAllocations>());

    if (!config.enabled) {
        return config;
    }
    if (config.max_allocations == 0u || config.max_allocations > kMaxPoolAllocations) {
        return std::nullopt;
    }
    if (config.type == PoolType::Static) {
        if (!config.source_interface.empty()) {
            return std::nullopt;
        }
        if (!range_within_same_subnet(config.ip_start, config.ip_size, config.subnet_mask)) {
            return std::nullopt;
        }
        const uint32_t subnet_base = config.ip_start & config.subnet_mask;
        if (!optional_ip_matches_subnet(config.gateway_active, config.gateway, subnet_base, config.subnet_mask)) {
            return std::nullopt;
        }
        if (!optional_ip_matches_subnet(config.dns_active, config.dns_server, subnet_base, config.subnet_mask)) {
            return std::nullopt;
        }
        return config;
    }

    if (config.source_interface.empty()) {
        return std::nullopt;
    }
    return config;
}

bool pool_config_is_valid(const PoolConfigSection& section) {
    return parse_pool_config(section).has_value();
}

bool pool_snapshot_matches_static_config(const Ipv4PoolStaticConfig& config, const PoolSnapshot& snapshot) {
    return
        snapshot.configured == config.enabled &&
        snapshot.valid == config.enabled &&
        snapshot.ip_start == config.ip_start &&
        snapshot.ip_size == config.ip_size &&
        snapshot.subnet_mask == config.subnet_mask &&
        snapshot.gateway_active == config.gateway_active &&
        snapshot.gateway == config.gateway &&
        snapshot.dns_active == config.dns_active &&
        snapshot.dns_server == config.dns_server;
}

bool pool_source_snapshot_is_valid(const PoolSourceSnapshot& snapshot) {
    if (!snapshot.valid) {
        return false;
    }
    if (!range_within_same_subnet(snapshot.ip_start, snapshot.ip_size, snapshot.subnet_mask)) {
        return false;
    }
    const uint32_t subnet_base = snapshot.ip_start & snapshot.subnet_mask;
    if (!optional_ip_matches_subnet(snapshot.gateway_active, snapshot.gateway, subnet_base, snapshot.subnet_mask)) {
        return false;
    }
    if (!optional_ip_matches_subnet(snapshot.dns_active, snapshot.dns_server, subnet_base, snapshot.subnet_mask)) {
        return false;
    }
    return true;
}

}  // namespace prf::net::pool::cfg
