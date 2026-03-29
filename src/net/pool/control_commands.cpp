#include "net/pool/control_commands.hpp"

#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <limits>
#include <string_view>

#include "control/config_helpers.hpp"
#include "control/errors.hpp"
#include "control/limits.hpp"
#include "control/response_writer.hpp"
#include "control/schema.hpp"
#include "hal/time.hpp"

namespace prf::net::pool {

namespace {

constexpr std::array<const char*, 5> kPoolTargets = {"info", "config", "leases", "schema", "set"};
constexpr std::array<prf::control::schema::FieldSpec, 28> kRuntimeFields{{
    {"id", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"enabled", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"type", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"source_interface", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"config_valid", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"runtime_ok", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"lease_count", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"configured", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"active", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"generation", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"ip_start", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"ip_size", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"subnet_mask", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"gateway_active", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"gateway", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"dns_active", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"dns_server", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"state", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"generation", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"ip_start", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"ip_count", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"expires_infinite", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"expires_in_s", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"client_id", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"client_id_hex", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"mac_valid", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"mac", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"connected", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
}};
constexpr std::string_view kRootPrefix = "/ip/pool/";
constexpr std::string_view kListPath = "/ip/pool/list";
constexpr std::string_view kSchemaPath = "/ip/pool/schema";

const char* pool_type_name(const PoolType type) {
    switch (type) {
        case PoolType::Static:
            return "static";
        case PoolType::Dynamic:
            return "dynamic";
        default:
            return "unknown";
    }
}

const char* allocation_state_name(const PoolAllocationState state) {
    switch (state) {
        case PoolAllocationState::Offered:
            return "offered";
        case PoolAllocationState::Committed:
            return "committed";
        default:
            return "unknown";
    }
}

bool make_prefixed_key(
    std::span<char> storage,
    const std::string_view prefix,
    const std::string_view suffix,
    std::string_view* const out_key
) {
    if (out_key == nullptr || prefix.size() + suffix.size() > storage.size()) {
        return false;
    }
    std::memcpy(storage.data(), prefix.data(), prefix.size());
    std::memcpy(storage.data() + prefix.size(), suffix.data(), suffix.size());
    *out_key = std::string_view(storage.data(), prefix.size() + suffix.size());
    return true;
}

template <typename EmitFn>
bool add_prefixed_value(
    prf::control::ResponseWriter* const out_response,
    const std::string_view prefix,
    const std::string_view suffix,
    EmitFn&& emit_value
) {
    if (out_response == nullptr) {
        return false;
    }
    char key_storage[48]{};
    std::string_view key{};
    return make_prefixed_key(key_storage, prefix, suffix, &key) && out_response->wire_add_key_text(key) && emit_value(*out_response);
}

bool add_prefixed_bool(
    prf::control::ResponseWriter* const out_response,
    const std::string_view prefix,
    const std::string_view suffix,
    const bool value
) {
    return add_prefixed_value(out_response, prefix, suffix, [value](prf::control::ResponseWriter& out) { return out.wire_add_bool(value); });
}

bool add_prefixed_u64(
    prf::control::ResponseWriter* const out_response,
    const std::string_view prefix,
    const std::string_view suffix,
    const uint64_t value
) {
    return add_prefixed_value(out_response, prefix, suffix, [value](prf::control::ResponseWriter& out) { return out.wire_add_u64(value); });
}

bool add_prefixed_text(
    prf::control::ResponseWriter* const out_response,
    const std::string_view prefix,
    const std::string_view suffix,
    const std::string_view value
) {
    return add_prefixed_value(out_response, prefix, suffix, [value](prf::control::ResponseWriter& out) { return out.wire_add_text(value); });
}

bool add_prefixed_ipv4(
    prf::control::ResponseWriter* const out_response,
    const std::string_view prefix,
    const std::string_view suffix,
    const uint32_t value
) {
    return add_prefixed_value(out_response, prefix, suffix, [value](prf::control::ResponseWriter& out) { return out.wire_add_u64(value); });
}

bool add_effective_snapshot_fields(
    prf::control::ResponseWriter* const out_response,
    const std::string_view prefix,
    const PoolSnapshot& snapshot
) {
    if (out_response == nullptr) {
        return false;
    }
    return add_prefixed_bool(out_response, prefix, "configured", snapshot.configured) &&
           add_prefixed_bool(out_response, prefix, "active", snapshot.valid) &&
           add_prefixed_u64(out_response, prefix, "generation", snapshot.generation) &&
           add_prefixed_ipv4(out_response, prefix, "ip_start", snapshot.ip_start) &&
           add_prefixed_u64(out_response, prefix, "ip_size", snapshot.ip_size) &&
           add_prefixed_ipv4(out_response, prefix, "subnet_mask", snapshot.subnet_mask) &&
           add_prefixed_bool(out_response, prefix, "gateway_active", snapshot.gateway_active) &&
           add_prefixed_ipv4(out_response, prefix, "gateway", snapshot.gateway) &&
           add_prefixed_bool(out_response, prefix, "dns_active", snapshot.dns_active) &&
           add_prefixed_ipv4(out_response, prefix, "dns_server", snapshot.dns_server);
}

bool add_pool_identity_fields(
    prf::control::ResponseWriter* const out_response,
    const std::string_view prefix,
    const cfg::PoolConfigSection& section
) {
    if (out_response == nullptr) {
        return false;
    }
    const char* const section_name = section.raw_view().section_name();
    return add_prefixed_text(out_response, prefix, "id", section_name != nullptr ? section_name : "") &&
           add_prefixed_bool(out_response, prefix, "enabled", section.get<cfg::PoolEnabled>()) &&
           add_prefixed_text(
               out_response,
               prefix,
               "type",
               pool_type_name(section.get<cfg::PoolTypeKey>() == "dynamic" ? PoolType::Dynamic : PoolType::Static)
           ) &&
           add_prefixed_text(out_response, prefix, "source_interface", section.get<cfg::PoolSourceInterface>()) &&
           add_prefixed_bool(out_response, prefix, "config_valid", cfg::pool_config_is_valid(section));
}

bool append_hex_text_wire(prf::control::ResponseWriter* const out, std::span<const uint8_t> bytes) {
    if (out == nullptr) {
        return false;
    }
    constexpr char kHexDigits[] = "0123456789abcdef";
    std::array<char, 64> storage{};
    if ((bytes.size() * 2u) > storage.size()) {
        return false;
    }
    size_t used = 0u;
    for (const uint8_t byte : bytes) {
        storage[used++] = kHexDigits[(byte >> 4) & 0x0Fu];
        storage[used++] = kHexDigits[byte & 0x0Fu];
    }
    return out->wire_add_text(std::string_view(storage.data(), used));
}

bool append_printable_client_id_wire(prf::control::ResponseWriter* const out, const PoolClientIdentity& client) {
    if (out == nullptr) {
        return false;
    }
    std::array<char, sizeof(PoolClientIdentity::client_id)> text{};
    const size_t text_len = static_cast<size_t>(client.client_id_len);
    if (text_len > text.size()) {
        return false;
    }
    for (size_t i = 0; i < text_len; ++i) {
        const unsigned char ch = static_cast<unsigned char>(client.client_id[i]);
        text[i] = std::isprint(ch) ? static_cast<char>(ch) : '.';
    }
    return out->wire_add_text(std::string_view(text.data(), text_len));
}

struct LeaseListEmitContext final {
    prf::control::ResponseWriter* out_response = nullptr;
    uint64_t now_ms = 0u;
};

bool append_lease_list_item_visitor(const PoolAllocationEntryView& entry, void* const user_ctx) {
    auto* const ctx = static_cast<LeaseListEmitContext*>(user_ctx);
    if (ctx == nullptr || ctx->out_response == nullptr) {
        return false;
    }
    auto* const out = ctx->out_response;
    const bool has_expires = entry.allocation.expires_at_ms != std::numeric_limits<uint64_t>::max();
    const bool has_mac = entry.client.mac_valid;
    const size_t item_pairs = 8u + (has_expires ? 1u : 0u) + (has_mac ? 1u : 0u);
    if (!out->wire_begin_map(item_pairs) ||
        !out->wire_add_key_text("state") ||
        !out->wire_add_text(allocation_state_name(entry.allocation.state)) ||
        !out->wire_add_key_text("generation") ||
        !out->wire_add_u64(entry.allocation.generation) ||
        !out->wire_add_key_text("ip_start") ||
        !out->wire_add_u64(entry.allocation.ip_start) ||
        !out->wire_add_key_text("ip_count") ||
        !out->wire_add_u64(entry.allocation.ip_count) ||
        !out->wire_add_key_text("expires_infinite") ||
        !out->wire_add_bool(!has_expires) ||
        !out->wire_add_key_text("client_id") ||
        !append_printable_client_id_wire(out, entry.client) ||
        !out->wire_add_key_text("client_id_hex") ||
        !append_hex_text_wire(
            out,
            std::span<const uint8_t>(entry.client.client_id.data(), static_cast<size_t>(entry.client.client_id_len))
        ) ||
        !out->wire_add_key_text("mac_valid") ||
        !out->wire_add_bool(entry.client.mac_valid)) {
        return false;
    }

    if (has_expires) {
        const uint64_t remaining_ms = entry.allocation.expires_at_ms > ctx->now_ms ? (entry.allocation.expires_at_ms - ctx->now_ms) : 0u;
        if (!out->wire_add_key_text("expires_in_s") || !out->wire_add_u64((remaining_ms + 999u) / 1000u)) {
            return false;
        }
    }
    if (has_mac) {
        if (!out->wire_add_key_text("mac") ||
            !append_hex_text_wire(out, std::span<const uint8_t>(entry.client.mac.data(), entry.client.mac.size()))) {
            return false;
        }
    }
    return true;
}

}  // namespace

PoolControlCommands::PoolControlCommands(Ipv4PoolManager& pool_manager, const std::span<cfg::PoolConfigSection* const> pool_sections)
    : pool_manager_(pool_manager),
      pool_sections_(pool_sections),
      read_targets_{{
          ReadTarget{"info", &PoolControlCommands::append_pool_info},
          ReadTarget{"config", &PoolControlCommands::append_pool_config},
          ReadTarget{"leases", &PoolControlCommands::append_pool_leases},
          ReadTarget{"schema", &PoolControlCommands::append_pool_schema},
      }},
      descriptors_{{
          prf::control::CommandDescriptor{
              kListPath.data(),
              prf::control::MatchMode::Exact,
              prf::control::AuthPolicy::PublicRead,
              &PoolControlCommands::handle_list,
              this,
          },
          prf::control::CommandDescriptor{
              kSchemaPath.data(),
              prf::control::MatchMode::Exact,
              prf::control::AuthPolicy::PublicRead,
              &PoolControlCommands::handle_root_schema,
              this,
          },
          prf::control::CommandDescriptor{
              kRootPrefix.data(),
              prf::control::MatchMode::Prefix,
              prf::control::AuthPolicy::PublicRead,
              &PoolControlCommands::handle_pool,
              this,
          },
      }} {}

void PoolControlCommands::handle_list(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices&,
    void* const user_ctx
) {
    auto* const self = static_cast<PoolControlCommands*>(user_ctx);
    if (self == nullptr || out_response == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return;
    }
    if (!request.args.empty()) {
        out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        return;
    }
    if (!self->append_pool_list(out_response)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
    }
}

void PoolControlCommands::handle_root_schema(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices&,
    void* const user_ctx
) {
    auto* const self = static_cast<PoolControlCommands*>(user_ctx);
    if (self == nullptr || out_response == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return;
    }
    if (!request.args.empty()) {
        out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        return;
    }
    if (!self->append_root_schema(out_response)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
    }
}

void PoolControlCommands::handle_pool(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices&,
    void* const user_ctx
) {
    auto* const self = static_cast<PoolControlCommands*>(user_ctx);
    if (self == nullptr || out_response == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return;
    }
    if (!request.path.starts_with(kRootPrefix)) {
        out_response->set_error(prf::control::ErrorCode::NotFound);
        return;
    }
    const std::string_view relative = request.path.substr(kRootPrefix.size());
    const size_t slash = relative.find('/');
    if (slash == std::string_view::npos || slash == 0u || slash + 1u >= relative.size()) {
        out_response->set_error(prf::control::ErrorCode::NotFound);
        return;
    }
    const std::string_view pool_id = relative.substr(0u, slash);
    const std::string_view target = relative.substr(slash + 1u);
    cfg::PoolConfigSection* const section = self->find_section(pool_id);
    if (section == nullptr) {
        out_response->set_error(prf::control::ErrorCode::NotFound);
        return;
    }
    if (target == "schema") {
        if (!self->append_pool_schema(*section, out_response)) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return;
    }

    if (target == "leases") {
        if (!self->append_pool_leases(*section, out_response)) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return;
    }
    if (target == "info" || target == "config") {
        size_t values_pairs = 2u;
        if (target == "config") {
            values_pairs += section->raw_view().key_specs().size();
        } else {
            PoolSnapshot snapshot{};
            const char* const section_name = section->raw_view().section_name();
            const bool runtime_ok = section_name != nullptr && self->pool_manager_.snapshot_pool(section_name, &snapshot);
            values_pairs += runtime_ok ? 17u : 7u;
        }
        if (!out_response->wire_begin_ok_response(prf::control::protocol::wire::Kind::Data, request.path, 1u) ||
            !out_response->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Values)) ||
            !out_response->wire_begin_map(values_pairs) ||
            !out_response->wire_add_key_text("module") ||
            !out_response->wire_add_text("pool") ||
            !out_response->wire_add_key_text("pool_id") ||
            !out_response->wire_add_text(pool_id) ||
            !(target == "info" ? self->append_pool_info(*section, out_response) : self->append_pool_config(*section, out_response))) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return;
    }
    if (target == "set") {
        if (!request.signer_is_admin) {
            out_response->set_error(prf::control::ErrorCode::Unauthorized);
            return;
        }
        if (!self->apply_set(request, *section, out_response) && out_response->ok()) {
            out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        }
        return;
    }

    out_response->set_error(prf::control::ErrorCode::NotFound);
}

cfg::PoolConfigSection* PoolControlCommands::find_section(const std::string_view pool_id) const {
    for (cfg::PoolConfigSection* const section : pool_sections_) {
        if (section == nullptr) {
            continue;
        }
        const char* const section_name = section->raw_view().section_name();
        if (section_name != nullptr && pool_id == section_name) {
            return section;
        }
    }
    return nullptr;
}

bool PoolControlCommands::dispatch_read_target(
    cfg::PoolConfigSection& section,
    const std::string_view target,
    prf::control::ResponseWriter* const out_response
) const {
    if (out_response == nullptr) {
        return false;
    }
    for (const auto& entry : read_targets_) {
        if (entry.name != target) {
            continue;
        }
        if (!(this->*entry.handler)(section, out_response)) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return true;
    }
    return false;
}

bool PoolControlCommands::append_pool_list(prf::control::ResponseWriter* const out_response) const {
    if (out_response == nullptr) {
        return false;
    }
    size_t item_count = 0u;
    for (cfg::PoolConfigSection* const section : pool_sections_) {
        if (section == nullptr) {
            continue;
        }
        const char* const section_name = section->raw_view().section_name();
        if (section_name != nullptr) {
            ++item_count;
        }
    }
    if (item_count > prf::control::kControlMaxListItemCount) {
        return false;
    }

    if (!out_response->wire_begin_ok_response(prf::control::protocol::wire::Kind::List, kListPath, 1u) ||
        !out_response->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Items)) ||
        !out_response->wire_begin_array(item_count)) {
        return false;
    }
    for (cfg::PoolConfigSection* const section : pool_sections_) {
        if (section == nullptr) {
            continue;
        }
        const char* const section_name = section->raw_view().section_name();
        if (section_name == nullptr) {
            continue;
        }
        PoolSnapshot snapshot{};
        const bool runtime_ok = section_name != nullptr && pool_manager_.snapshot_pool(section_name, &snapshot);
        const uint64_t lease_count = section_name != nullptr ? pool_manager_.list_allocations(section_name, nullptr, 0u) : 0u;
        const bool type_dynamic = section->get<cfg::PoolTypeKey>() == "dynamic";
        if (!out_response->wire_begin_map(8u) ||
            !out_response->wire_add_key_text("id") ||
            !out_response->wire_add_text(section_name) ||
            !out_response->wire_add_key_text("enabled") ||
            !out_response->wire_add_bool(section->get<cfg::PoolEnabled>()) ||
            !out_response->wire_add_key_text("type") ||
            !out_response->wire_add_text(type_dynamic ? "dynamic" : "static") ||
            !out_response->wire_add_key_text("source_interface") ||
            !out_response->wire_add_text(section->get<cfg::PoolSourceInterface>()) ||
            !out_response->wire_add_key_text("config_valid") ||
            !out_response->wire_add_bool(cfg::pool_config_is_valid(*section)) ||
            !out_response->wire_add_key_text("runtime_ok") ||
            !out_response->wire_add_bool(runtime_ok) ||
            !out_response->wire_add_key_text("active") ||
            !out_response->wire_add_bool(runtime_ok && snapshot.valid) ||
            !out_response->wire_add_key_text("lease_count") ||
            !out_response->wire_add_u64(lease_count)) {
            return false;
        }
    }
    return true;
}

bool PoolControlCommands::append_pool_info(
    cfg::PoolConfigSection& section,
    prf::control::ResponseWriter* const out_response
) const {
    if (out_response == nullptr) {
        return false;
    }
    if (!add_pool_identity_fields(out_response, "", section)) {
        return false;
    }
    PoolSnapshot snapshot{};
    const char* const section_name = section.raw_view().section_name();
    const bool runtime_ok = section_name != nullptr && pool_manager_.snapshot_pool(section_name, &snapshot);
    if (!out_response->wire_add_key_text("runtime_ok") ||
        !out_response->wire_add_bool(runtime_ok) ||
        !out_response->wire_add_key_text("lease_count") ||
        !out_response->wire_add_u64(section_name != nullptr ? pool_manager_.list_allocations(section_name, nullptr, 0u) : 0u)) {
        return false;
    }
    if (runtime_ok) {
        return add_effective_snapshot_fields(out_response, "", snapshot);
    }
    return true;
}

bool PoolControlCommands::append_pool_config(
    cfg::PoolConfigSection& section,
    prf::control::ResponseWriter* const out_response
) const {
    return prf::control::encode_section_wire_values(section, out_response);
}

bool PoolControlCommands::append_pool_leases(
    cfg::PoolConfigSection& section,
    prf::control::ResponseWriter* const out_response
) const {
    if (out_response == nullptr) {
        return false;
    }
    const char* const section_name = section.raw_view().section_name();
    if (section_name == nullptr) {
        return false;
    }
    const size_t lease_count = pool_manager_.visit_allocations(section_name, nullptr, nullptr);
    if (lease_count > prf::control::kControlMaxListItemCount) {
        return false;
    }
    char path_storage[96]{};
    const int path_len = std::snprintf(path_storage, sizeof(path_storage), "/ip/pool/%s/leases", section_name);
    if (path_len <= 0 || static_cast<size_t>(path_len) >= sizeof(path_storage)) {
        return false;
    }
    if (!out_response->wire_begin_ok_response(
            prf::control::protocol::wire::Kind::List,
            std::string_view(path_storage, static_cast<size_t>(path_len)),
            1u
        ) ||
        !out_response->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Items)) ||
        !out_response->wire_begin_array(lease_count)) {
        return false;
    }
    LeaseListEmitContext ctx{};
    ctx.out_response = out_response;
    ctx.now_ms = prf::hal::time::now_ms();
    return pool_manager_.visit_allocations(section_name, &append_lease_list_item_visitor, &ctx) == lease_count;
}

bool PoolControlCommands::append_pool_schema(
    cfg::PoolConfigSection& section,
    prf::control::ResponseWriter* const out_response
) const {
    if (out_response == nullptr) {
        return false;
    }
    const char* const section_name = section.raw_view().section_name();
    if (section_name == nullptr) {
        return false;
    }
    char path_storage[96]{};
    const int path_len = std::snprintf(path_storage, sizeof(path_storage), "/ip/pool/%s/schema", section_name);
    if (path_len <= 0 || static_cast<size_t>(path_len) >= sizeof(path_storage)) {
        return false;
    }
    const auto specs = section.raw_view().key_specs();
    return prf::control::schema::append_schema_target(
        out_response,
        std::string_view(path_storage, static_cast<size_t>(path_len)),
        std::span<const char* const>(kPoolTargets.data(), kPoolTargets.size()),
        std::span<const prf::config::SectionKeySpec>(specs.data(), specs.size()),
        prf::control::protocol::wire::AccessMode::ReadWrite,
        std::span<const prf::control::schema::FieldSpec>(kRuntimeFields.data(), kRuntimeFields.size())
    );
}

bool PoolControlCommands::append_root_schema(prf::control::ResponseWriter* const out_response) const {
    if (out_response == nullptr) {
        return false;
    }
    constexpr std::array<prf::control::schema::DescriptorView, 3> kSchemaDescriptors{{
        {"/ip/pool/list", prf::control::AuthPolicy::PublicRead, prf::control::MatchMode::Exact},
        {"/ip/pool/schema", prf::control::AuthPolicy::PublicRead, prf::control::MatchMode::Exact},
        {"/ip/pool/<pool>/schema", prf::control::AuthPolicy::PublicRead, prf::control::MatchMode::Exact},
    }};
    return prf::control::schema::append_schema_catalog(
        out_response,
        kSchemaPath,
        std::span<const prf::control::schema::DescriptorView>(kSchemaDescriptors.data(), kSchemaDescriptors.size()),
        "/ip/pool/"
    );
}

bool PoolControlCommands::apply_set(
    const prf::control::Request& request,
    cfg::PoolConfigSection& section,
    prf::control::ResponseWriter* const out_response
) {
    return prf::control::apply_section_update_wire(request, request.path, out_response, section);
}

}  // namespace prf::net::pool
