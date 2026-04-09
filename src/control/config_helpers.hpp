#pragma once

#include <array>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cbor/cbor.hpp"
#include "config/config_value.hpp"
#include "control/errors.hpp"
#include "control/limits.hpp"
#include "control/request.hpp"
#include "control/response_writer.hpp"

namespace prf::control {

/// Converts a decoded CBOR scalar into the matching config storage value.
inline bool cbor_to_config_value(
    const prf::cbor::Value& in,
    const prf::config::SectionKeySpec* const key_spec,
    prf::config::ConfigValue* const out
) {
    if (out == nullptr) {
        return false;
    }
    if (key_spec != nullptr && key_spec->schema_type == prf::config::ConfigSchemaType::Ip4) {
        uint64_t raw = 0u;
        if (in.as_uint64(&raw) && raw <= 0xFFFFFFFFu) {
            *out = prf::config::ConfigValue(raw);
            return true;
        }
        return false;
    }

    bool b = false;
    int64_t i = 0;
    uint64_t u = 0;
    double d = 0.0;
    std::string s{};
    std::vector<uint8_t> bytes{};

    switch (in.type()) {
        case prf::cbor::ValueType::Bool:
            return in.as_bool(&b) ? ((*out = prf::config::ConfigValue(b)), true) : false;
        case prf::cbor::ValueType::Int64:
            return in.as_int64(&i) ? ((*out = prf::config::ConfigValue(i)), true) : false;
        case prf::cbor::ValueType::UInt64:
            return in.as_uint64(&u) ? ((*out = prf::config::ConfigValue(u)), true) : false;
        case prf::cbor::ValueType::Double:
            return in.as_double(&d) ? ((*out = prf::config::ConfigValue(d)), true) : false;
        case prf::cbor::ValueType::String:
            return in.as_string(&s) ? ((*out = prf::config::ConfigValue(std::move(s))), true) : false;
        case prf::cbor::ValueType::Bytes:
            return in.as_bytes(&bytes) ? ((*out = prf::config::ConfigValue(std::move(bytes))), true) : false;
        default:
            return false;
    }
}

inline bool cbor_to_config_value(const prf::cbor::Value& in, prf::config::ConfigValue* const out) {
    return cbor_to_config_value(in, nullptr, out);
}

/// Converts a borrowed request scalar into the matching config storage value.
///
/// Note: string/bytes variants intentionally materialize owning storage.
/// Config layer owns these values by contract, so this boundary keeps
/// control exchange borrowed while allowing config persistence semantics.
inline bool request_to_config_value(
    const prf::control::RequestValueView& in,
    const prf::config::SectionKeySpec* const key_spec,
    prf::config::ConfigValue* const out
) {
    if (out == nullptr) {
        return false;
    }
    if (key_spec != nullptr && key_spec->schema_type == prf::config::ConfigSchemaType::Ip4) {
        uint64_t raw = 0u;
        if (in.as_uint64(&raw) && raw <= 0xFFFFFFFFu) {
            *out = prf::config::ConfigValue(raw);
            return true;
        }
        return false;
    }

    bool b = false;
    int64_t i = 0;
    uint64_t u = 0;
    double d = 0.0;
    std::string_view s{};
    std::span<const uint8_t> bytes{};

    const auto target_type = (key_spec != nullptr) ? key_spec->default_value.type() : prf::config::ConfigValueType::Bytes;

    switch (in.type) {
        case prf::control::RequestValueType::Bool:
            return in.as_bool(&b) ? ((*out = prf::config::ConfigValue(b)), true) : false;
        case prf::control::RequestValueType::Int64:
            if (!in.as_int64(&i)) {
                return false;
            }
            if (key_spec != nullptr && target_type == prf::config::ConfigValueType::UInt64) {
                if (i < 0) {
                    return false;
                }
                *out = prf::config::ConfigValue(static_cast<uint64_t>(i));
                return true;
            }
            if (key_spec != nullptr && target_type == prf::config::ConfigValueType::Double) {
                *out = prf::config::ConfigValue(static_cast<double>(i));
                return true;
            }
            *out = prf::config::ConfigValue(i);
            return true;
        case prf::control::RequestValueType::UInt64:
            if (!in.as_uint64(&u)) {
                return false;
            }
            if (key_spec != nullptr && target_type == prf::config::ConfigValueType::Int64) {
                if (u > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
                    return false;
                }
                *out = prf::config::ConfigValue(static_cast<int64_t>(u));
                return true;
            }
            if (key_spec != nullptr && target_type == prf::config::ConfigValueType::Double) {
                *out = prf::config::ConfigValue(static_cast<double>(u));
                return true;
            }
            *out = prf::config::ConfigValue(u);
            return true;
        case prf::control::RequestValueType::Double:
            return in.as_double(&d) ? ((*out = prf::config::ConfigValue(d)), true) : false;
        case prf::control::RequestValueType::String:
            return in.as_string(&s) ? ((*out = prf::config::ConfigValue(std::string(s))), true) : false;
        case prf::control::RequestValueType::Bytes:
            return in.as_bytes(&bytes) ? ((*out = prf::config::ConfigValue(std::vector<uint8_t>(bytes.begin(), bytes.end()))), true)
                                       : false;
        default:
            return false;
    }
}

inline bool request_to_config_value(const prf::control::RequestValueView& in, prf::config::ConfigValue* const out) {
    return request_to_config_value(in, nullptr, out);
}

/// Converts a stored config value into a CBOR value for control replies.
inline bool config_to_cbor_value(
    const prf::config::ConfigValue& in,
    const prf::config::SectionKeySpec* const key_spec,
    prf::cbor::Value* const out
) {
    if (out == nullptr) {
        return false;
    }
    if (key_spec != nullptr && key_spec->schema_type == prf::config::ConfigSchemaType::Ip4) {
        uint64_t raw = 0u;
        return in.as_uint64(&raw) && raw <= 0xFFFFFFFFu ? ((*out = prf::cbor::Value(raw)), true) : false;
    }

    bool b = false;
    int64_t i = 0;
    uint64_t u = 0;
    double d = 0.0;
    std::string s{};
    std::vector<uint8_t> bytes{};

    switch (in.type()) {
        case prf::config::ConfigValueType::Bool:
            return in.as_bool(&b) ? ((*out = prf::cbor::Value(b)), true) : false;
        case prf::config::ConfigValueType::Int64:
            return in.as_int64(&i) ? ((*out = prf::cbor::Value(i)), true) : false;
        case prf::config::ConfigValueType::UInt64:
            return in.as_uint64(&u) ? ((*out = prf::cbor::Value(u)), true) : false;
        case prf::config::ConfigValueType::Double:
            return in.as_double(&d) ? ((*out = prf::cbor::Value(d)), true) : false;
        case prf::config::ConfigValueType::String:
            return in.as_string(&s) ? ((*out = prf::cbor::Value(std::move(s))), true) : false;
        case prf::config::ConfigValueType::Bytes:
            return in.as_bytes(&bytes) ? ((*out = prf::cbor::Value(std::move(bytes))), true) : false;
        default:
            return false;
    }
}

inline bool config_to_cbor_value(const prf::config::ConfigValue& in, prf::cbor::Value* const out) {
    return config_to_cbor_value(in, nullptr, out);
}

/// Encodes the current committed view of a config section into a flat CBOR map.
template <typename Section>
inline bool encode_section(const Section& section, prf::cbor::StringKeyValueMap* const out) {
    if (out == nullptr) {
        return false;
    }
    for (const auto& key_spec : section.raw_view().key_specs()) {
        prf::config::ConfigValue config_value{};
        if (!section.raw_view().get_value(key_spec.key, &config_value)) {
            continue;
        }
        prf::cbor::Value value{};
        if (!config_to_cbor_value(config_value, &key_spec, &value)) {
            continue;
        }
        out->emplace_back(std::string(key_spec.key), std::move(value));
    }
    return true;
}

/// Encodes section values into currently-open wire map (`key -> scalar`).
template <typename Section>
inline bool encode_section_wire_values(const Section& section, ResponseWriter* const out) {
    if (out == nullptr) {
        return false;
    }
    for (const auto& key_spec : section.raw_view().key_specs()) {
        prf::config::ConfigValue config_value{};
        if (!section.raw_view().get_value(key_spec.key, &config_value)) {
            continue;
        }

        if (!out->wire_add_key_text(key_spec.key)) {
            return false;
        }

        if (key_spec.schema_type == prf::config::ConfigSchemaType::Ip4) {
            uint64_t raw = 0u;
            if (config_value.as_uint64(&raw) && !out->wire_add_u64(raw)) {
                return false;
            }
            continue;
        }

        bool b = false;
        int64_t i = 0;
        uint64_t u = 0;
        double d = 0.0;
        std::string_view s{};
        std::span<const uint8_t> bytes{};

        switch (config_value.type()) {
            case prf::config::ConfigValueType::Bool:
                if (config_value.as_bool(&b) && !out->wire_add_bool(b)) {
                    return false;
                }
                break;
            case prf::config::ConfigValueType::Int64:
                if (config_value.as_int64(&i) && !out->wire_add_i64(i)) {
                    return false;
                }
                break;
            case prf::config::ConfigValueType::UInt64:
                if (config_value.as_uint64(&u) && !out->wire_add_u64(u)) {
                    return false;
                }
                break;
            case prf::config::ConfigValueType::Double:
                if (config_value.as_double(&d) && !out->wire_add_double(d)) {
                    return false;
                }
                break;
            case prf::config::ConfigValueType::String:
                if (config_value.as_string_view(&s) && !out->wire_add_text(s)) {
                    return false;
                }
                break;
            case prf::config::ConfigValueType::Bytes:
                if (config_value.as_bytes_view(&bytes) && !out->wire_add_bytes(bytes)) {
                    return false;
                }
                break;
            default:
                break;
        }
    }
    return true;
}

/// Applies request update and returns wire `kind=data` + `30=values` envelope.
template <typename Section>
inline bool apply_section_update_wire(
    const Request& request,
    const std::string_view path,
    ResponseWriter* const out_response,
    Section& section
) {
    if (out_response == nullptr) {
        return false;
    }
    if (request.args.empty()) {
        out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        return false;
    }
    if (request.args.size() > prf::control::kControlMaxRequestFields) {
        out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        return false;
    }
    std::array<prf::config::ConfigSectionUpdate, prf::control::kControlMaxRequestFields> updates{};
    size_t update_count = 0u;
    for (const auto& arg : request.args) {
        const prf::config::SectionKeySpec* key_spec = nullptr;
        for (const auto& candidate : section.raw_view().key_specs()) {
            if (candidate.key == arg.key) {
                key_spec = &candidate;
                break;
            }
        }
        if (key_spec == nullptr) {
            out_response->set_error(prf::control::ErrorCode::InvalidRequest);
            return false;
        }
        prf::config::ConfigValue config_value{};
        if (!request_to_config_value(arg.value, key_spec, &config_value)) {
            out_response->set_error(prf::control::ErrorCode::InvalidRequest);
            return false;
        }
        updates[update_count++] = prf::config::ConfigSectionUpdate{arg.key, std::move(config_value)};
    }
    if (update_count == 0u) {
        out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        return false;
    }
    bool invalid_update = false;
    if (!section.raw_view().apply_updates_atomically(
            std::span<const prf::config::ConfigSectionUpdate>(updates.data(), update_count),
            &invalid_update
        )) {
        out_response->set_error(invalid_update ? prf::control::ErrorCode::InvalidRequest : prf::control::ErrorCode::ServiceUnavailable);
        return false;
    }
    if (!out_response->wire_begin_ok_response(protocol::wire::Kind::Data, path, 1u) ||
        !out_response->wire_add_key_u64(static_cast<uint64_t>(protocol::wire::ResponseKey::Values)) ||
        !out_response->wire_begin_map(section.raw_view().key_specs().size()) ||
        !encode_section_wire_values(section, out_response)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return false;
    }
    return true;
}

}  // namespace prf::control
