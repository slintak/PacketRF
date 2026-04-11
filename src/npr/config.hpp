#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "config/key_descriptor.hpp"
#include "config/section_schema.hpp"
#include "config/typed_section.hpp"
#include "config/validators.hpp"

#ifndef NPR_RADIO_MODULATION_ID
#define NPR_RADIO_MODULATION_ID 21
#endif

#ifndef NPR_RADIO_NETWORK_ID
#define NPR_RADIO_NETWORK_ID 0
#endif

#ifndef NPR_RADIO_TX_POWER
#define NPR_RADIO_TX_POWER 5
#endif

#ifndef NPR_RADIO_RX_ONLY
#define NPR_RADIO_RX_ONLY 0
#endif

#ifndef NPR_RADIO_FREQ_MHZ
#define NPR_RADIO_FREQ_MHZ 437.000
#endif

#ifndef NPR_RADIO_FREQ_SHIFT_MHZ
#define NPR_RADIO_FREQ_SHIFT_MHZ 0.000
#endif

#ifndef NPR_RADIO_CALLSIGN
#define NPR_RADIO_CALLSIGN ""
#endif

#ifndef NPR_RADIO_REQUESTED_IP_SIZE
#define NPR_RADIO_REQUESTED_IP_SIZE 4
#endif

namespace npr::cfg {

/// Supported NPR runtime roles.
enum class NprRole : uint8_t {
    Slave = 0u,
    Master,
};

/// Minimum IP pool size used by NPR client requests.
/// Current runtime policy requires at least two addresses:
/// - first address is consumed by USB service interface (us0) in DHCP mode
/// - remaining addresses can be delegated to DHCP clients/dependent services
inline constexpr uint64_t kMinRequestedIpPoolSize = 2u;

namespace validators {

/// Validates modulation profile id against known NPR profile id set.
bool modulation_id(prf::config::ConfigValue* value);
/// Validates NPR runtime role string (`slave|master`).
bool role(prf::config::ConfigValue* value);
/// Validates callsign suffix content and maximum length.
bool callsign(prf::config::ConfigValue* value);
/// Validates requested NPR slave IP pool size and normalizes `N>=2`.
bool slave_requested_ip_size(prf::config::ConfigValue* value);
/// Validates NPR master pool section name used for server-side allocation.
bool master_pool(prf::config::ConfigValue* value);

}  // namespace validators

/// Computes default requested IP pool size from build-time option.
/// Keeps backward compatibility with older build configs that used smaller values.
inline uint64_t default_requested_ip_pool_size() {
    const uint64_t configured = static_cast<uint64_t>(NPR_RADIO_REQUESTED_IP_SIZE);
    return (configured < kMinRequestedIpPoolSize) ? kMinRequestedIpPoolSize : configured;
}

/// Default role for current runtime.
inline std::string default_role() {
    return "slave";
}

#define NPR_CONFIG_KEY_TABLE(X)                                                                                           \
    X(Role, "role", std::string, default_role(), &validators::role)                                                      \
    X(Callsign, "callsign", std::string, std::string(NPR_RADIO_CALLSIGN), &validators::callsign)                       \
    X(ModulationId, "modulation_id", uint64_t, static_cast<uint64_t>(NPR_RADIO_MODULATION_ID), &validators::modulation_id) \
    X(NetworkId, "network_id", uint64_t, static_cast<uint64_t>(NPR_RADIO_NETWORK_ID), ::prf::config::validator_u64_mask<0x0Fu>) \
    X(TxPowerRaw, "tx_power_raw", uint64_t, static_cast<uint64_t>(NPR_RADIO_TX_POWER), ::prf::config::validator_u64_mask<0x7Fu>) \
    X(RxOnly, "rx_only", bool, static_cast<bool>(NPR_RADIO_RX_ONLY != 0), nullptr)                                      \
    X(CenterFrequencyMhz, "center_frequency_mhz", double, static_cast<double>(NPR_RADIO_FREQ_MHZ), nullptr)            \
    X(FreqShiftMhz, "freq_shift_mhz", double, static_cast<double>(NPR_RADIO_FREQ_SHIFT_MHZ), nullptr)                  \
    X(RadioEnabled, "radio_enabled", bool, false, nullptr)                                                               \
    X(SlaveRequestedIpSize, "slave_requested_ip_size", uint64_t, default_requested_ip_pool_size(), &validators::slave_requested_ip_size) \
    X(MasterPool, "master_pool", std::string, std::string("pool3"), &validators::master_pool)

NPR_CONFIG_KEY_TABLE(CONFIG_DEFINE_KEY_STRUCT_VALIDATED)

/// NPR section schema definition used by typed config facade.
/// Keeps all NPR keys, types, and defaults in one place.
struct NprConfigSectionDefinition final {
    /// Builds schema for one NPR section instance, for example `npr1` or `npr2`.
    static prf::config::SectionSchema schema(const std::string& section_name) {
        using prf::config::SectionKeySpec;
        std::vector<SectionKeySpec> keys{};
        keys.reserve(24u);
        NPR_CONFIG_KEY_TABLE(CONFIG_APPEND_KEY_SPEC_VALIDATED)
        return prf::config::SectionSchema(section_name, std::move(keys));
    }
};

/// Typed wrapper for NPR configuration section.
using NprConfigSection = prf::config::TypedConfigSection<NprConfigSectionDefinition>;

/// Convenience helper that builds NPR section schema by section name.
inline prf::config::SectionSchema make_npr_section_schema(const std::string& section_name) {
    return NprConfigSectionDefinition::schema(section_name);
}

/// Parses effective NPR role from typed config.
inline NprRole effective_role(const NprConfigSection& section) {
    const std::string role = section.get<Role>();
    return (role == "master") ? NprRole::Master : NprRole::Slave;
}

/// Returns slave requested pool size.
inline uint64_t effective_slave_ip_pool(const NprConfigSection& section) {
    return section.get<SlaveRequestedIpSize>();
}

/// Returns pool section name used by NPR master for IP allocation.
inline std::string effective_master_pool(const NprConfigSection& section) {
    return section.get<MasterPool>();
}

#undef NPR_CONFIG_KEY_TABLE

}  // namespace npr::cfg
