#pragma once

#include <string>
#include <utility>
#include <vector>

#include "config/key_descriptor.hpp"
#include "config/section_schema.hpp"
#include "config/typed_section.hpp"

namespace prf::net::cfg {

/// Parsed default-route policy from routing config.
struct DefaultRoutePolicy final {
    bool none = false;
    bool auto_select = true;
    std::string interface_name{};
};

namespace validators {

/// Validates routing default-interface selector (`none|auto|<iface_name>`).
bool default_interface(prf::config::ConfigValue* value);

}  // namespace validators

/// Default routing policy for current single-radio profile.
inline std::string default_default_interface() {
    return "auto";
}

#define PRF_NET_ROUTING_CONFIG_KEY_TABLE(X) \
    X(DefaultInterfaceKey, "default_interface", std::string, default_default_interface(), &validators::default_interface)

PRF_NET_ROUTING_CONFIG_KEY_TABLE(CONFIG_DEFINE_KEY_STRUCT_VALIDATED)

/// Typed schema definition for routing section such as `routing1`.
struct RoutingConfigSectionDefinition final {
    static prf::config::SectionSchema schema(const std::string& section_name) {
        using prf::config::SectionKeySpec;
        std::vector<SectionKeySpec> keys{};
        keys.reserve(1u);
        PRF_NET_ROUTING_CONFIG_KEY_TABLE(CONFIG_APPEND_KEY_SPEC_VALIDATED)
        return prf::config::SectionSchema(section_name, std::move(keys));
    }
};

/// Typed routing config facade.
using RoutingConfigSection = prf::config::TypedConfigSection<RoutingConfigSectionDefinition>;

inline prf::config::SectionSchema make_routing_section_schema(const std::string& section_name) {
    return RoutingConfigSectionDefinition::schema(section_name);
}

/// Parses stored routing selector into runtime policy.
inline DefaultRoutePolicy effective_default_route_policy(const RoutingConfigSection& section) {
    const std::string raw = section.get<DefaultInterfaceKey>();
    DefaultRoutePolicy policy{};
    if (raw == "none") {
        policy.none = true;
        policy.auto_select = false;
        return policy;
    }
    if (raw == "auto") {
        policy.none = false;
        policy.auto_select = true;
        return policy;
    }
    policy.none = false;
    policy.auto_select = false;
    policy.interface_name = raw;
    return policy;
}

#undef PRF_NET_ROUTING_CONFIG_KEY_TABLE

}  // namespace prf::net::cfg
