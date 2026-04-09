#pragma once

#include <span>
#include <string_view>

#include "control/auth_policy.hpp"
#include "control/command_descriptor.hpp"
#include "control/protocol/wire_format.hpp"
#include "control/response_writer.hpp"
#include "config/section_schema.hpp"

namespace prf::control::schema {

struct DescriptorView final {
    std::string_view path{};
    prf::control::AuthPolicy auth_policy = prf::control::AuthPolicy::PublicRead;
    prf::control::MatchMode match_mode = prf::control::MatchMode::Exact;
};

struct FieldSpec final {
    std::string_view name{};
    prf::control::protocol::wire::WireType type = prf::control::protocol::wire::WireType::String;
    prf::control::protocol::wire::AccessMode access = prf::control::protocol::wire::AccessMode::ReadOnly;
};

/// Stable string form used by introspection replies.
const char* config_value_type_name(prf::config::ConfigValueType type);
/// Stable string form used by introspection replies for one schema key.
const char* config_schema_type_name(const prf::config::SectionKeySpec& spec);
/// Stable string form used by introspection replies.
const char* auth_policy_name(prf::control::AuthPolicy policy);
/// Stable string form used by introspection replies.
const char* match_mode_name(prf::control::MatchMode mode);
/// Converts auth policy to compact wire enum.
prf::control::protocol::wire::AuthPolicy auth_policy_wire(prf::control::AuthPolicy policy);
/// Converts match mode to compact wire enum.
prf::control::protocol::wire::MatchMode match_mode_wire(prf::control::MatchMode mode);
/// Converts section key schema/default type to compact wire enum.
prf::control::protocol::wire::WireType config_schema_wire_type(const prf::config::SectionKeySpec& spec);
/// Converts one config key spec to unified schema field metadata.
FieldSpec field_spec_from_config_key(
    const prf::config::SectionKeySpec& spec,
    prf::control::protocol::wire::AccessMode access = prf::control::protocol::wire::AccessMode::ReadWrite
);

/// Appends full `kind=schema_catalog` response in arrays-first wire model.
bool append_schema_catalog(
    ResponseWriter* out,
    std::string_view path,
    std::span<const DescriptorView> descriptors,
    std::string_view relative_to = {}
);

/// Appends full `kind=schema_catalog` response in arrays-first wire model.
bool append_schema_catalog(
    ResponseWriter* out,
    std::string_view path,
    std::span<const prf::control::CommandDescriptor> commands,
    std::string_view relative_to = {}
);

/// Appends full `kind=schema_target` response in arrays-first wire model.
bool append_schema_target(
    ResponseWriter* out,
    std::string_view path,
    std::span<const char* const> targets,
    std::span<const FieldSpec> fields
);

/// Appends full `kind=schema_target` response in arrays-first wire model.
bool append_schema_target(
    ResponseWriter* out,
    std::string_view path,
    std::span<const char* const> targets,
    std::span<const prf::config::SectionKeySpec> key_specs,
    prf::control::protocol::wire::AccessMode config_access = prf::control::protocol::wire::AccessMode::ReadWrite,
    std::span<const FieldSpec> runtime_fields = {}
);

}  // namespace prf::control::schema
