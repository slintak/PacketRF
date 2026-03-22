#pragma once

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "cbor/cbor.hpp"
#include "config/config_store.hpp"
#include "config/config_value.hpp"
#include "config/key_descriptor.hpp"
#include "config/section_schema.hpp"
#include "config/typed_section.hpp"
#include "config/validators.hpp"

namespace prf::config::test_support {

inline std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("npr_cfg_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

inline SectionSchema make_sample_schema(const std::string& section_name) {
    std::vector<SectionKeySpec> keys{};
    keys.push_back(SectionKeySpec{"enabled", ConfigValue(true)});
    keys.push_back(SectionKeySpec{"count", ConfigValue(static_cast<uint64_t>(7u))});
    keys.push_back(SectionKeySpec{"name", ConfigValue(std::string("default-name"))});
    return SectionSchema(section_name, std::move(keys));
}

namespace typed_section_fixture {

inline constexpr uint64_t kMinRequestedIpPoolSize = 2u;

namespace validators {

inline bool modulation_id(ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    uint64_t modulation = 0u;
    if (!value->as_uint64(&modulation)) {
        return false;
    }
    switch (modulation) {
        case 21u:
        case 24u:
            return true;
        default:
            return false;
    }
}

inline bool requested_ip_pool_size(ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    uint64_t requested = 0u;
    if (!value->as_uint64(&requested)) {
        return false;
    }
    if (requested < kMinRequestedIpPoolSize) {
        requested = kMinRequestedIpPoolSize;
    }
    *value = ConfigValue(requested);
    return true;
}

}  // namespace validators

#define TEST_CONFIG_KEY_TABLE(X)                                                                                             \
    X(Callsign, "callsign", std::string, std::string(""), ::prf::config::validator_string_max_len<13u>)                   \
    X(ModulationId, "modulation_id", uint64_t, static_cast<uint64_t>(21u), &validators::modulation_id)                    \
    X(NetworkId, "network_id", uint64_t, static_cast<uint64_t>(0u), ::prf::config::validator_u64_mask<0x0Fu>)             \
    X(TxPowerRaw, "tx_power_raw", uint64_t, static_cast<uint64_t>(5u), ::prf::config::validator_u64_mask<0x7Fu>)          \
    X(RequestedIpPoolSize, "requested_ip_pool_size", uint64_t, static_cast<uint64_t>(kMinRequestedIpPoolSize), &validators::requested_ip_pool_size)

TEST_CONFIG_KEY_TABLE(CONFIG_DEFINE_KEY_STRUCT_VALIDATED)

struct TestConfigSectionDefinition final {
    static SectionSchema schema(const std::string& section_name) {
        std::vector<SectionKeySpec> keys{};
        keys.reserve(8u);
        TEST_CONFIG_KEY_TABLE(CONFIG_APPEND_KEY_SPEC_VALIDATED)
        return SectionSchema(section_name, std::move(keys));
    }
};

using TestConfigSection = TypedConfigSection<TestConfigSectionDefinition>;

inline SectionSchema make_test_section_schema(const std::string& section_name) {
    return TestConfigSectionDefinition::schema(section_name);
}

#undef TEST_CONFIG_KEY_TABLE

}  // namespace typed_section_fixture

}  // namespace prf::config::test_support
