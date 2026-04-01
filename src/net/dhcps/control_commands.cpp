#include "net/dhcps/control_commands.hpp"

#include <array>
#include <cstdio>
#include <cstring>

#include "control/config_helpers.hpp"
#include "control/errors.hpp"
#include "control/limits.hpp"
#include "control/response_writer.hpp"
#include "control/schema.hpp"
#include "hal/time.hpp"

namespace prf::net::dhcps {

namespace {

constexpr std::array<const char*, 5> kServerTargets = {"info", "config", "leases", "schema", "set"};
constexpr std::array<prf::control::schema::FieldSpec, 29> kRuntimeFields{{
    {"enabled", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"config_valid", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"runtime_active", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"interface", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"pool", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"interface_valid", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"pool_valid", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"server_ip", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"subnet_mask", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"pool_generation", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"lease_count", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"offer_count", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"session_capacity", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"send_router", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"send_dns", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"send_ntp", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"domain_name", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"mtu_active", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"mtu", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"state", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"ip", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"expires_in_s", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"client_id_kind", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"client_id_hex", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"mac", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"hostname", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"connected", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"module", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"server_id", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
}};
constexpr std::string_view kRootPrefix = "/ip/dhcps/";
constexpr std::string_view kListPath = "/ip/dhcps/list";
constexpr std::string_view kSchemaPath = "/ip/dhcps/schema";

}  // namespace

DhcpServerControlCommands::DhcpServerControlCommands(
    DhcpServerManager& manager,
    const std::span<cfg::DhcpServerConfigSection* const> sections
)
    : manager_(manager),
      sections_(sections),
      read_targets_{{
          ReadTarget{"info", &DhcpServerControlCommands::append_info},
          ReadTarget{"config", &DhcpServerControlCommands::append_config},
          ReadTarget{"leases", &DhcpServerControlCommands::append_leases},
          ReadTarget{"schema", &DhcpServerControlCommands::append_schema},
      }},
      descriptors_{{
          prf::control::CommandDescriptor{kListPath.data(), prf::control::MatchMode::Exact, prf::control::AuthPolicy::PublicRead, &DhcpServerControlCommands::handle_list, this},
          prf::control::CommandDescriptor{kSchemaPath.data(), prf::control::MatchMode::Exact, prf::control::AuthPolicy::PublicRead, &DhcpServerControlCommands::handle_root_schema, this},
          prf::control::CommandDescriptor{kRootPrefix.data(), prf::control::MatchMode::Prefix, prf::control::AuthPolicy::PublicRead, &DhcpServerControlCommands::handle_server, this},
      }} {}

void DhcpServerControlCommands::handle_list(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices&,
    void* const user_ctx
) {
    auto* const self = static_cast<DhcpServerControlCommands*>(user_ctx);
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
    if (!self->append_list(out_response)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
    }
}

void DhcpServerControlCommands::handle_root_schema(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices&,
    void* const user_ctx
) {
    auto* const self = static_cast<DhcpServerControlCommands*>(user_ctx);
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

void DhcpServerControlCommands::handle_server(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices&,
    void* const user_ctx
) {
    auto* const self = static_cast<DhcpServerControlCommands*>(user_ctx);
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
    const std::string_view server_id = relative.substr(0u, slash);
    const std::string_view target = relative.substr(slash + 1u);
    cfg::DhcpServerConfigSection* const section = self->find_section(server_id);
    if (section == nullptr) {
        out_response->set_error(prf::control::ErrorCode::NotFound);
        return;
    }
    if (target == "schema") {
        if (!self->append_schema(*section, out_response)) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return;
    }

    if (target == "info" || target == "config") {
        const size_t values_pairs = (target == "info")
            ? 21u
            : (2u + section->raw_view().key_specs().size());
        if (!out_response->wire_begin_ok_response(prf::control::protocol::wire::Kind::Data, request.path, 1u) ||
            !out_response->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Values)) ||
            !out_response->wire_begin_map(values_pairs) ||
            !out_response->wire_add_key_text("module") ||
            !out_response->wire_add_text("dhcps") ||
            !out_response->wire_add_key_text("server_id") ||
            !out_response->wire_add_text(server_id)) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
            return;
        }
    }
    if (self->dispatch_read_target(*section, target, out_response)) {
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

cfg::DhcpServerConfigSection* DhcpServerControlCommands::find_section(const std::string_view server_id) const {
    for (cfg::DhcpServerConfigSection* const section : sections_) {
        if (section == nullptr) {
            continue;
        }
        const char* const name = section->raw_view().section_name();
        if (name != nullptr && server_id == name) {
            return section;
        }
    }
    return nullptr;
}

bool DhcpServerControlCommands::dispatch_read_target(
    cfg::DhcpServerConfigSection& section,
    const std::string_view target,
    prf::control::ResponseWriter* const out
) const {
    if (out == nullptr) {
        return false;
    }
    for (const auto& entry : read_targets_) {
        if (entry.name != target) {
            continue;
        }
        if (!(this->*entry.handler)(section, out)) {
            out->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return true;
    }
    return false;
}

bool DhcpServerControlCommands::append_list(prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }
    size_t item_count = 0u;
    for (cfg::DhcpServerConfigSection* const section : sections_) {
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
    if (!out->wire_begin_ok_response(prf::control::protocol::wire::Kind::List, kListPath, 1u) ||
        !out->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Items)) ||
        !out->wire_begin_array(item_count)) {
        return false;
    }
    for (cfg::DhcpServerConfigSection* const section : sections_) {
        if (section == nullptr) {
            continue;
        }
        const char* const section_name = section->raw_view().section_name();
        if (section_name == nullptr) {
            continue;
        }
        if (!out->wire_begin_map(5u) ||
            !out->wire_add_key_text("id") ||
            !out->wire_add_text(section_name) ||
            !out->wire_add_key_text("enabled") ||
            !out->wire_add_bool(section->get<cfg::DhcpEnabled>()) ||
            !out->wire_add_key_text("interface") ||
            !out->wire_add_text(section->get<cfg::DhcpInterface>()) ||
            !out->wire_add_key_text("pool") ||
            !out->wire_add_text(section->get<cfg::DhcpPool>()) ||
            !out->wire_add_key_text("config_valid") ||
            !out->wire_add_bool(cfg::dhcp_server_config_is_valid(*section))) {
            return false;
        }
    }
    return true;
}

bool DhcpServerControlCommands::append_info(cfg::DhcpServerConfigSection& section, prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }
    ServerStatusSnapshot snapshot{};
    if (!manager_.snapshot_server(section.raw_view().section_name(), &snapshot)) {
        return false;
    }
    return out->wire_add_key_text("enabled") &&
           out->wire_add_bool(snapshot.enabled) &&
           out->wire_add_key_text("config_valid") &&
           out->wire_add_bool(snapshot.config_valid) &&
           out->wire_add_key_text("runtime_active") &&
           out->wire_add_bool(snapshot.runtime_active) &&
           out->wire_add_key_text("interface") &&
           out->wire_add_text(snapshot.interface) &&
           out->wire_add_key_text("pool") &&
           out->wire_add_text(snapshot.pool) &&
           out->wire_add_key_text("interface_valid") &&
           out->wire_add_bool(snapshot.interface_valid) &&
           out->wire_add_key_text("pool_valid") &&
           out->wire_add_bool(snapshot.pool_valid) &&
           out->wire_add_key_text("server_ip") &&
           out->wire_add_u64(snapshot.server_ip) &&
           out->wire_add_key_text("subnet_mask") &&
           out->wire_add_u64(snapshot.subnet_mask) &&
           out->wire_add_key_text("pool_generation") &&
           out->wire_add_u64(snapshot.pool_generation) &&
           out->wire_add_key_text("lease_count") &&
           out->wire_add_u64(snapshot.lease_count) &&
           out->wire_add_key_text("offer_count") &&
           out->wire_add_u64(snapshot.offer_count) &&
           out->wire_add_key_text("session_capacity") &&
           out->wire_add_u64(snapshot.session_capacity) &&
           out->wire_add_key_text("send_router") &&
           out->wire_add_bool(snapshot.send_router) &&
           out->wire_add_key_text("send_dns") &&
           out->wire_add_bool(snapshot.send_dns) &&
           out->wire_add_key_text("send_ntp") &&
           out->wire_add_bool(snapshot.send_ntp) &&
           out->wire_add_key_text("domain_name") &&
           out->wire_add_text(snapshot.domain_name) &&
           out->wire_add_key_text("mtu_active") &&
           out->wire_add_bool(snapshot.mtu_active) &&
           out->wire_add_key_text("mtu") &&
           out->wire_add_u64(snapshot.mtu);
}

bool DhcpServerControlCommands::append_config(cfg::DhcpServerConfigSection& section, prf::control::ResponseWriter* const out) const {
    return out != nullptr && prf::control::encode_section_wire_values(section, out);
}

bool DhcpServerControlCommands::append_leases(cfg::DhcpServerConfigSection& section, prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }
    const char* const section_name = section.raw_view().section_name();
    if (section_name == nullptr) {
        return false;
    }
    const auto append_lease = [](const LeaseView& lease, void* const user_ctx) -> bool {
        auto* const out = static_cast<prf::control::ResponseWriter*>(user_ctx);
        if (out == nullptr) {
            return false;
        }
        const char* const state = lease.state == pool::PoolAllocationState::Committed ? "committed" : "offered";
        return out->wire_begin_map(8u) &&
               out->wire_add_key_text("state") &&
               out->wire_add_text(state) &&
               out->wire_add_key_text("ip") &&
               out->wire_add_u64(lease.ip) &&
               out->wire_add_key_text("expires_in_s") &&
               out->wire_add_u64(lease.expires_in_s) &&
               out->wire_add_key_text("client_id_kind") &&
               out->wire_add_u64(static_cast<uint64_t>(lease.client_id_kind)) &&
               out->wire_add_key_text("client_id_hex") &&
               out->wire_add_text(lease.client_id_hex) &&
               out->wire_add_key_text("mac") &&
               out->wire_add_text(lease.mac) &&
               out->wire_add_key_text("hostname") &&
               out->wire_add_text(lease.hostname) &&
               out->wire_add_key_text("pool_generation") &&
               out->wire_add_u64(lease.pool_generation);
    };
    const uint64_t now_ms = prf::hal::time::now_ms();
    const size_t count = manager_.visit_leases(section_name, now_ms, append_lease, nullptr);
    if (count > prf::control::kControlMaxListItemCount) {
        return false;
    }
    char path_storage[96]{};
    const int path_len = std::snprintf(path_storage, sizeof(path_storage), "/ip/dhcps/%s/leases", section_name);
    if (path_len <= 0 || static_cast<size_t>(path_len) >= sizeof(path_storage)) {
        return false;
    }
    if (!out->wire_begin_ok_response(
            prf::control::protocol::wire::Kind::List,
            std::string_view(path_storage, static_cast<size_t>(path_len)),
            1u
        ) ||
        !out->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Items)) ||
        !out->wire_begin_array(count)) {
        return false;
    }
    return manager_.visit_leases(section_name, now_ms, append_lease, out) == count;
}

bool DhcpServerControlCommands::append_schema(cfg::DhcpServerConfigSection& section, prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }
    const char* const section_name = section.raw_view().section_name();
    if (section_name == nullptr) {
        return false;
    }
    char path_storage[96]{};
    const int path_len = std::snprintf(path_storage, sizeof(path_storage), "/ip/dhcps/%s/schema", section_name);
    if (path_len <= 0 || static_cast<size_t>(path_len) >= sizeof(path_storage)) {
        return false;
    }
    return prf::control::schema::append_schema_target(
        out,
        std::string_view(path_storage, static_cast<size_t>(path_len)),
        std::span<const char* const>(kServerTargets.data(), kServerTargets.size()),
        std::span<const prf::config::SectionKeySpec>(section.raw_view().key_specs().data(), section.raw_view().key_specs().size()),
        prf::control::protocol::wire::AccessMode::ReadWrite,
        std::span<const prf::control::schema::FieldSpec>(kRuntimeFields.data(), kRuntimeFields.size())
    );
}

bool DhcpServerControlCommands::append_root_schema(prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }
    constexpr std::array<prf::control::schema::DescriptorView, 3> kSchemaDescriptors{{
        {"/ip/dhcps/list", prf::control::AuthPolicy::PublicRead, prf::control::MatchMode::Exact},
        {"/ip/dhcps/schema", prf::control::AuthPolicy::PublicRead, prf::control::MatchMode::Exact},
        {"/ip/dhcps/<server>/schema", prf::control::AuthPolicy::PublicRead, prf::control::MatchMode::Exact},
    }};
    return prf::control::schema::append_schema_catalog(
        out,
        kSchemaPath,
        std::span<const prf::control::schema::DescriptorView>(kSchemaDescriptors.data(), kSchemaDescriptors.size()),
        "/ip/dhcps/"
    );
}

bool DhcpServerControlCommands::apply_set(
    const prf::control::Request& request,
    cfg::DhcpServerConfigSection& section,
    prf::control::ResponseWriter* const out
) {
    return prf::control::apply_section_update_wire(request, request.path, out, section);
}

}  // namespace prf::net::dhcps
