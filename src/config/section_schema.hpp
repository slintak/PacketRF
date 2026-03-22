#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "config/config_value.hpp"

#ifndef PRF_IPV4_U32
#define PRF_IPV4_U32(a, b, c, d)                                                                        \
    ((static_cast<uint32_t>((a) & 0xFFu) << 24u) | (static_cast<uint32_t>((b) & 0xFFu) << 16u) |      \
     (static_cast<uint32_t>((c) & 0xFFu) << 8u) | static_cast<uint32_t>((d) & 0xFFu))
#endif

#ifndef PRF_IPV4_U64
#define PRF_IPV4_U64(a, b, c, d) static_cast<uint64_t>(PRF_IPV4_U32(a, b, c, d))
#endif

namespace prf::config {

using ConfigValueValidator = bool (*)(ConfigValue* value);

/// Semantic schema type exposed through control introspection.
///
/// The underlying stored `ConfigValue` type remains authoritative for config
/// persistence. This enum refines how selected keys are presented and encoded
/// over management interfaces.
enum class ConfigSchemaType : uint8_t {
    Default = 0,
    Ip4 = 1,
};

struct SectionKeySpec final {
    std::string key;
    ConfigValue default_value;
    ConfigValueValidator validator = nullptr;
    ConfigSchemaType schema_type = ConfigSchemaType::Default;
};

class SectionSchema final {
public:
    SectionSchema() = default;
    SectionSchema(std::string section_name, std::vector<SectionKeySpec> key_specs)
        : section_name_(std::move(section_name)), key_specs_(std::move(key_specs)) {}

    const std::string& section_name() const { return section_name_; }
    const std::vector<SectionKeySpec>& key_specs() const { return key_specs_; }

    const SectionKeySpec* find_key(const std::string_view key) const {
        for (const auto& spec : key_specs_) {
            if (spec.key == key) {
                return &spec;
            }
        }
        return nullptr;
    }

private:
    std::string section_name_{};
    std::vector<SectionKeySpec> key_specs_{};
};

inline void mark_schema_key_type(
    std::vector<SectionKeySpec>* const keys,
    const std::string_view key_name,
    const ConfigSchemaType schema_type
) {
    if (keys == nullptr) {
        return;
    }
    for (auto& key : *keys) {
        if (key.key == key_name) {
            key.schema_type = schema_type;
            return;
        }
    }
}

}  // namespace prf::config
