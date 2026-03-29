#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "config/key_descriptor.hpp"
#include "config/section_schema.hpp"
#include "config/typed_section.hpp"
#include "net/pool/pool_types.hpp"

/// Pool configuration schema and validation helpers used by runtime scenarios
/// to open `poolX` config sections.
///
/// This namespace owns the persistent representation of one pool and translates
/// it into a normalized `Ipv4PoolStaticConfig` consumed by `Ipv4PoolManager`.
namespace prf::net::pool::cfg {

/// Normalized parsed configuration of one pool section.
///
/// The same structure is used for both static and dynamic pools. Dynamic pools
/// ignore the static address fields and instead use `source_interface` to bind
/// to a runtime publisher such as `np2`.
struct Ipv4PoolStaticConfig final {
    /// `true` when the pool is enabled in config.
    bool enabled = false;
    /// Pool addressing mode.
    PoolType type = PoolType::Static;
    /// Name of runtime source interface for dynamic pools, e.g. `np2`.
    std::string source_interface{};
    /// First IPv4 address for static pools.
    uint32_t ip_start = 0u;
    /// Number of addresses in static pool.
    uint32_t ip_size = 0u;
    /// Subnet mask for static pool.
    uint32_t subnet_mask = 0u;
    /// `true` when gateway is configured.
    bool gateway_active = false;
    /// Optional gateway within same subnet.
    uint32_t gateway = 0u;
    /// `true` when DNS server is configured.
    bool dns_active = false;
    /// Optional DNS server within same subnet.
    uint32_t dns_server = 0u;
    /// Maximum number of runtime allocation entries reserved for this pool.
    uint16_t max_allocations = 0u;
};

namespace validators {

/// Validates pool type string (`static|dynamic`).
bool pool_type(prf::config::ConfigValue* value);
/// Validates per-pool runtime allocation budget.
bool max_allocations(prf::config::ConfigValue* value);

}  // namespace validators

/// Factory-default profile used to seed one named `poolX` section.
///
/// Defaults are intentionally scenario-oriented rather than purely generic:
/// `pool1` is reserved for NPR slave learned addressing and `pool3` for the
/// NPR master static client range. Remaining pools stay disabled and empty
/// until explicitly configured.
struct PoolSectionDefaults final {
    bool enabled = false;
    std::string type = "static";
    std::string source_interface{};
    uint64_t ip_start = 0u;
    uint64_t ip_size = 0u;
    uint64_t subnet_mask = 0u;
    bool gateway_active = false;
    uint64_t gateway = 0u;
    bool dns_active = false;
    uint64_t dns_server = 0u;
    uint64_t max_allocations = 8u;
};

/// Default config value for `type`.
inline std::string default_pool_type() {
    return "static";
}

#define PRF_NET_POOL_CONFIG_KEY_TABLE(X) \
    X(PoolEnabled, "enabled", bool, false, nullptr) \
    X(PoolTypeKey, "type", std::string, default_pool_type(), &validators::pool_type) \
    X(PoolSourceInterface, "source_interface", std::string, std::string(), nullptr) \
    X(PoolIpStart, "ip_start", uint64_t, static_cast<uint64_t>(0u), nullptr) \
    X(PoolIpSize, "ip_size", uint64_t, static_cast<uint64_t>(0u), nullptr) \
    X(PoolSubnetMask, "subnet_mask", uint64_t, static_cast<uint64_t>(0u), nullptr) \
    X(PoolGatewayActive, "gateway_active", bool, false, nullptr) \
    X(PoolGateway, "gateway", uint64_t, static_cast<uint64_t>(0u), nullptr) \
    X(PoolDnsActive, "dns_active", bool, false, nullptr) \
    X(PoolDnsServer, "dns_server", uint64_t, static_cast<uint64_t>(0u), nullptr) \
    X(PoolMaxAllocations, "max_allocations", uint64_t, static_cast<uint64_t>(8u), &validators::max_allocations)

PRF_NET_POOL_CONFIG_KEY_TABLE(CONFIG_DEFINE_KEY_STRUCT_VALIDATED)

/// Returns factory defaults for one named pool section.
///
/// Example:
/// @code
/// auto defaults = prf::net::pool::cfg::pool_section_defaults("pool1");
/// // defaults.type == "dynamic", defaults.source_interface == "np2"
/// @endcode
PoolSectionDefaults pool_section_defaults(std::string_view section_name);

/// Typed section definition for one `poolX` config section.
///
/// Scenarios typically open several of these sections explicitly and pass them
/// to `Ipv4PoolManager::init(...)`.
struct PoolConfigSectionDefinition final {
    /// Builds schema for one named pool section.
    /// @param section_name Persistent section identifier such as `pool1`.
    /// @return Schema describing all supported pool keys.
    static prf::config::SectionSchema schema(const std::string& section_name) {
        using prf::config::SectionKeySpec;
        const PoolSectionDefaults defaults = pool_section_defaults(section_name);
        std::vector<SectionKeySpec> keys{};
        keys.reserve(11u);
        keys.push_back(SectionKeySpec{std::string(PoolEnabled::name()), prf::config::ConfigValue(defaults.enabled), PoolEnabled::validator()});
        keys.push_back(SectionKeySpec{std::string(PoolTypeKey::name()), prf::config::ConfigValue(defaults.type), PoolTypeKey::validator()});
        keys.push_back(SectionKeySpec{std::string(PoolSourceInterface::name()), prf::config::ConfigValue(defaults.source_interface), PoolSourceInterface::validator()});
        keys.push_back(SectionKeySpec{
            std::string(PoolIpStart::name()),
            prf::config::ConfigValue(defaults.ip_start),
            PoolIpStart::validator(),
            prf::config::ConfigSchemaType::Ip4,
        });
        keys.push_back(SectionKeySpec{std::string(PoolIpSize::name()), prf::config::ConfigValue(defaults.ip_size), PoolIpSize::validator()});
        keys.push_back(SectionKeySpec{
            std::string(PoolSubnetMask::name()),
            prf::config::ConfigValue(defaults.subnet_mask),
            PoolSubnetMask::validator(),
            prf::config::ConfigSchemaType::Ip4,
        });
        keys.push_back(SectionKeySpec{std::string(PoolGatewayActive::name()), prf::config::ConfigValue(defaults.gateway_active), PoolGatewayActive::validator()});
        keys.push_back(SectionKeySpec{
            std::string(PoolGateway::name()),
            prf::config::ConfigValue(defaults.gateway),
            PoolGateway::validator(),
            prf::config::ConfigSchemaType::Ip4,
        });
        keys.push_back(SectionKeySpec{std::string(PoolDnsActive::name()), prf::config::ConfigValue(defaults.dns_active), PoolDnsActive::validator()});
        keys.push_back(SectionKeySpec{
            std::string(PoolDnsServer::name()),
            prf::config::ConfigValue(defaults.dns_server),
            PoolDnsServer::validator(),
            prf::config::ConfigSchemaType::Ip4,
        });
        keys.push_back(SectionKeySpec{std::string(PoolMaxAllocations::name()), prf::config::ConfigValue(defaults.max_allocations), PoolMaxAllocations::validator()});
        return prf::config::SectionSchema(section_name, std::move(keys));
    }
};

/// Strongly typed config facade for one pool section.
using PoolConfigSection = prf::config::TypedConfigSection<PoolConfigSectionDefinition>;

/// Convenience helper mirroring `PoolConfigSectionDefinition::schema`.
inline prf::config::SectionSchema make_pool_section_schema(const std::string& section_name) {
    return PoolConfigSectionDefinition::schema(section_name);
}

/// Parses and validates one typed pool section into normalized runtime config.
///
/// Example:
/// @code
/// auto section = prf::net::pool::cfg::PoolConfigSection(...);
/// auto parsed = prf::net::pool::cfg::parse_pool_config(section);
/// if (parsed && parsed->enabled) {
///     // Safe to pass to pool runtime
/// }
/// @endcode
///
/// @param section Typed pool section facade.
/// @return Parsed config on success, `std::nullopt` when config is invalid.
std::optional<Ipv4PoolStaticConfig> parse_pool_config(const PoolConfigSection& section);
/// Returns whether a typed pool section is currently valid.
bool pool_config_is_valid(const PoolConfigSection& section);
/// Checks whether a static config and effective snapshot describe the same pool shape.
bool pool_snapshot_matches_static_config(const Ipv4PoolStaticConfig& config, const PoolSnapshot& snapshot);
/// Validates a live dynamic source snapshot before it becomes an effective pool.
bool pool_source_snapshot_is_valid(const PoolSourceSnapshot& snapshot);

#undef PRF_NET_POOL_CONFIG_KEY_TABLE

}  // namespace prf::net::pool::cfg
