#include "control/schema.hpp"

#include <array>
#include <cstddef>
#include <string_view>

#include "config/config_value.hpp"
#include "control/limits.hpp"

namespace prf::control::schema {
const char* config_value_type_name(const prf::config::ConfigValueType type) {
    switch (type) {
        case prf::config::ConfigValueType::Bool:
            return "bool";
        case prf::config::ConfigValueType::Int64:
            return "int64";
        case prf::config::ConfigValueType::UInt64:
            return "uint64";
        case prf::config::ConfigValueType::Double:
            return "double";
        case prf::config::ConfigValueType::String:
            return "string";
        case prf::config::ConfigValueType::Bytes:
            return "bytes";
        default:
            return "unknown";
    }
}

const char* config_schema_type_name(const prf::config::SectionKeySpec& spec) {
    if (spec.schema_type == prf::config::ConfigSchemaType::Ip4) {
        return "ip4";
    }
    return config_value_type_name(spec.default_value.type());
}

const char* auth_policy_name(const prf::control::AuthPolicy policy) {
    switch (policy) {
        case prf::control::AuthPolicy::PublicRead:
            return "public_read";
        case prf::control::AuthPolicy::Signed:
            return "signed";
        case prf::control::AuthPolicy::AdminOnly:
            return "admin_only";
        default:
            return "unknown";
    }
}

const char* match_mode_name(const prf::control::MatchMode mode) {
    switch (mode) {
        case prf::control::MatchMode::Exact:
            return "exact";
        case prf::control::MatchMode::Prefix:
            return "prefix";
        default:
            return "unknown";
    }
}

prf::control::protocol::wire::AuthPolicy auth_policy_wire(const prf::control::AuthPolicy policy) {
    switch (policy) {
        case prf::control::AuthPolicy::PublicRead:
            return prf::control::protocol::wire::AuthPolicy::PublicRead;
        case prf::control::AuthPolicy::Signed:
            return prf::control::protocol::wire::AuthPolicy::Signed;
        case prf::control::AuthPolicy::AdminOnly:
            return prf::control::protocol::wire::AuthPolicy::AdminOnly;
        default:
            return prf::control::protocol::wire::AuthPolicy::PublicRead;
    }
}

prf::control::protocol::wire::MatchMode match_mode_wire(const prf::control::MatchMode mode) {
    switch (mode) {
        case prf::control::MatchMode::Exact:
            return prf::control::protocol::wire::MatchMode::Exact;
        case prf::control::MatchMode::Prefix:
            return prf::control::protocol::wire::MatchMode::Prefix;
        default:
            return prf::control::protocol::wire::MatchMode::Exact;
    }
}

prf::control::protocol::wire::WireType config_schema_wire_type(const prf::config::SectionKeySpec& spec) {
    if (spec.schema_type == prf::config::ConfigSchemaType::Ip4) {
        return prf::control::protocol::wire::WireType::Ip4;
    }
    switch (spec.default_value.type()) {
        case prf::config::ConfigValueType::Bool:
            return prf::control::protocol::wire::WireType::Bool;
        case prf::config::ConfigValueType::Int64:
            return prf::control::protocol::wire::WireType::Int64;
        case prf::config::ConfigValueType::UInt64:
            return prf::control::protocol::wire::WireType::UInt64;
        case prf::config::ConfigValueType::Double:
            return prf::control::protocol::wire::WireType::Double;
        case prf::config::ConfigValueType::String:
            return prf::control::protocol::wire::WireType::String;
        case prf::config::ConfigValueType::Bytes:
            return prf::control::protocol::wire::WireType::Bytes;
        default:
            return prf::control::protocol::wire::WireType::String;
    }
}

bool append_schema_catalog(
    ResponseWriter* const out,
    const std::string_view path,
    const std::span<const DescriptorView> descriptors,
    const std::string_view relative_to
) {
    if (out == nullptr || path.empty()) {
        return false;
    }

    size_t descriptor_count = 0u;
    for (const auto& descriptor : descriptors) {
        if (descriptor.path.empty()) {
            continue;
        }
        std::string_view descriptor_path(descriptor.path);
        if (!relative_to.empty()) {
            if (!descriptor_path.starts_with(relative_to)) {
                continue;
            }
        }
        ++descriptor_count;
    }
    if (descriptor_count > prf::control::kControlMaxSchemaDescriptorCount) {
        return false;
    }

    if (!out->wire_begin_ok_response(prf::control::protocol::wire::Kind::SchemaCatalog, path, 1u) ||
        !out->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Descriptors)) ||
        !out->wire_begin_array(descriptor_count)) {
        return false;
    }

    for (const auto& descriptor : descriptors) {
        if (descriptor.path.empty()) {
            continue;
        }
        std::string_view descriptor_path(descriptor.path);
        if (!relative_to.empty()) {
            if (!descriptor_path.starts_with(relative_to)) {
                continue;
            }
            descriptor_path.remove_prefix(relative_to.size());
        }

        if (!out->wire_begin_map(3u) ||
            !out->wire_add_key_u64(0u) ||
            !out->wire_add_text(descriptor_path) ||
            !out->wire_add_key_u64(1u) ||
            !out->wire_add_u64(static_cast<uint64_t>(auth_policy_wire(descriptor.auth_policy))) ||
            !out->wire_add_key_u64(2u) ||
            !out->wire_add_u64(static_cast<uint64_t>(match_mode_wire(descriptor.match_mode)))) {
            return false;
        }
    }
    return true;
}

bool append_schema_catalog(
    ResponseWriter* const out,
    const std::string_view path,
    const std::span<const prf::control::CommandDescriptor> commands,
    const std::string_view relative_to
) {
    std::array<DescriptorView, prf::control::kControlMaxSchemaDescriptorCount> storage{};
    size_t index = 0u;
    for (const auto& command : commands) {
        if (command.path == nullptr) {
            continue;
        }
        if (index >= storage.size()) {
            return false;
        }
        storage[index++] = DescriptorView{command.path, command.auth_policy, command.match_mode};
    }
    return append_schema_catalog(
        out,
        path,
        std::span<const DescriptorView>(storage.data(), index),
        relative_to
    );
}

FieldSpec field_spec_from_config_key(
    const prf::config::SectionKeySpec& spec,
    const prf::control::protocol::wire::AccessMode access
) {
    return FieldSpec{
        spec.key,
        config_schema_wire_type(spec),
        access,
    };
}

bool append_schema_target(
    ResponseWriter* const out,
    const std::string_view path,
    const std::span<const char* const> targets,
    const std::span<const FieldSpec> fields
) {
    if (out == nullptr || path.empty()) {
        return false;
    }
    if (targets.size() > prf::control::kControlMaxCollectionCount ||
        fields.size() > prf::control::kControlMaxSchemaFieldCount) {
        return false;
    }

    const size_t payload_pairs = targets.empty() ? 1u : 2u;
    if (!out->wire_begin_ok_response(prf::control::protocol::wire::Kind::SchemaTarget, path, payload_pairs)) {
        return false;
    }

    if (!targets.empty()) {
        if (!out->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Targets)) ||
            !out->wire_begin_array(targets.size())) {
            return false;
        }
        for (const char* const target : targets) {
            if (target == nullptr || !out->wire_add_text(target)) {
                return false;
            }
        }
    }

    if (!out->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Fields)) ||
        !out->wire_begin_array(fields.size())) {
        return false;
    }
    for (const auto& field : fields) {
        if (field.name.empty()) {
            return false;
        }
        if (!out->wire_begin_map(3u) ||
            !out->wire_add_key_u64(0u) ||
            !out->wire_add_text(field.name) ||
            !out->wire_add_key_u64(1u) ||
            !out->wire_add_u64(static_cast<uint64_t>(field.type)) ||
            !out->wire_add_key_u64(2u) ||
            !out->wire_add_u64(static_cast<uint64_t>(field.access))) {
            return false;
        }
    }
    return true;
}

bool append_schema_target(
    ResponseWriter* const out,
    const std::string_view path,
    const std::span<const char* const> targets,
    const std::span<const prf::config::SectionKeySpec> key_specs,
    const prf::control::protocol::wire::AccessMode config_access,
    const std::span<const FieldSpec> runtime_fields
) {
    std::array<FieldSpec, prf::control::kControlMaxSchemaFieldCount> fields{};
    const size_t total = runtime_fields.size() + key_specs.size();
    if (total > fields.size()) {
        return false;
    }

    size_t index = 0u;
    for (const auto& runtime_field : runtime_fields) {
        fields[index++] = runtime_field;
    }
    for (const auto& key_spec : key_specs) {
        fields[index++] = field_spec_from_config_key(key_spec, config_access);
    }
    return append_schema_target(out, path, targets, std::span<const FieldSpec>(fields.data(), total));
}

}  // namespace prf::control::schema
