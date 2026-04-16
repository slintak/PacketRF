#include "npr/control/control_commands.hpp"

#include <array>
#include <cstring>
#include <string>
#include <string_view>

#include "control/config_helpers.hpp"
#include "control/errors.hpp"
#include "control/response_writer.hpp"
#include "control/schema.hpp"

namespace npr::rf {

namespace {

constexpr std::array<const char*, 5> kTargets = {"status", "config", "counters", "neighbors", "set"};
constexpr std::array<prf::control::schema::FieldSpec, 28> kRuntimeFields{{
    {"network_valid", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"network_revision", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"network_client_id", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"network_ip_start", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"network_ip_size", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"network_modem_ip", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"network_subnet_mask", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"network_default_route_active", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"network_default_route", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"network_dns_active", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"network_dns_value", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"sync_age_us", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"allocation_age_us", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"tx_frames", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"rx_frames", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"active_entries", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"id", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"callsign", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"ip_start", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"ip_size", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"rssi_ul_dbm", prf::control::protocol::wire::WireType::Double, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"rssi_dl_dbm", prf::control::protocol::wire::WireType::Double, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"rssi_local_dbm", prf::control::protocol::wire::WireType::Double, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"ber_ul_percent", prf::control::protocol::wire::WireType::Double, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"ber_dl_percent", prf::control::protocol::wire::WireType::Double, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"ta_km", prf::control::protocol::wire::WireType::Double, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"age_ms", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"connected", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
}};

}  // namespace

NprControlCommands::NprControlCommands(INprStatsSource& stats_source, npr::cfg::NprConfigSection& config_section, std::string iface_name)
    : stats_source_(stats_source),
      config_section_(config_section),
      iface_name_(std::move(iface_name)),
      prefix_path_("/interface/" + iface_name_ + "/"),
      read_targets_{{
          ReadTarget{"status", &NprControlCommands::append_status},
          ReadTarget{"config", &NprControlCommands::append_config},
          ReadTarget{"counters", &NprControlCommands::append_counters},
          ReadTarget{"neighbors", &NprControlCommands::append_neighbors},
          ReadTarget{"schema", &NprControlCommands::append_schema},
      }},
      descriptors_{{
          prf::control::CommandDescriptor{
              prefix_path_.c_str(),
              prf::control::MatchMode::Prefix,
              prf::control::AuthPolicy::PublicRead,
              &NprControlCommands::handle_interface,
              this,
          },
      }} {}

void NprControlCommands::handle_interface(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices&,
    void* const user_ctx
) {
    if (out_response == nullptr || user_ctx == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return;
    }

    auto& self = *static_cast<NprControlCommands*>(user_ctx);
    const std::string_view prefix(self.prefix_path_);
    if (!request.path.starts_with(prefix)) {
        out_response->set_error(prf::control::ErrorCode::NotFound);
        return;
    }
    const std::string_view target = request.path.substr(prefix.size());
    if (target == "schema") {
        if (!self.append_schema(out_response)) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return;
    }
    if (target == "set") {
        if (!request.signer_is_admin) {
            out_response->set_error(prf::control::ErrorCode::Unauthorized);
            return;
        }
        if (!self.apply_set(request, out_response)) {
            if (out_response->ok()) {
                out_response->set_error(prf::control::ErrorCode::InvalidRequest);
            }
            return;
        }
        return;
    }

    NprInterfaceStatsProvider provider(self.stats_source_, self.iface_name());
    const size_t target_pairs =
        target == "config" ? self.config_section_.raw_view().key_specs().size() :
                             provider.target_field_count(target);
    if (target_pairs == 0u) {
        out_response->set_error(prf::control::ErrorCode::NotFound);
        return;
    }
    if (!out_response->wire_begin_ok_response(prf::control::protocol::wire::Kind::Data, request.path, 1u) ||
        !out_response->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Values)) ||
        !out_response->wire_begin_map(3u + target_pairs) ||
        !out_response->wire_add_key_text("module") ||
        !out_response->wire_add_text("npr") ||
        !out_response->wire_add_key_text("iface") ||
        !out_response->wire_add_text(self.iface_name()) ||
        !out_response->wire_add_key_text("connected") ||
        !out_response->wire_add_bool(self.stats_source_.connected())) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    if (self.dispatch_read_target(target, out_response)) {
        return;
    }

    out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
}

bool NprControlCommands::dispatch_read_target(const std::string_view target, prf::control::ResponseWriter* const out_response) const {
    if (out_response == nullptr) {
        return false;
    }
    for (const auto& entry : read_targets_) {
        if (entry.name != target) {
            continue;
        }
        if (!(this->*entry.handler)(out_response)) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return true;
    }
    return false;
}

bool NprControlCommands::append_status(prf::control::ResponseWriter* const out) const {
    NprInterfaceStatsProvider provider(stats_source_, iface_name_);
    return provider.append_target_wire_values("status", out);
}

bool NprControlCommands::append_config(prf::control::ResponseWriter* const out) const {
    return prf::control::encode_section_wire_values(config_section_, out);
}

bool NprControlCommands::append_counters(prf::control::ResponseWriter* const out) const {
    NprInterfaceStatsProvider provider(stats_source_, iface_name_);
    return provider.append_target_wire_values("counters", out);
}

bool NprControlCommands::append_neighbors(prf::control::ResponseWriter* const out) const {
    NprInterfaceStatsProvider provider(stats_source_, iface_name_);
    return provider.append_target_wire_values("neighbors", out);
}

bool NprControlCommands::append_schema(prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }
    const std::string path = prefix_path_ + "schema";
    const auto specs = config_section_.raw_view().key_specs();
    return prf::control::schema::append_schema_target(
        out,
        path,
        std::span<const char* const>(kTargets.data(), kTargets.size()),
        std::span<const prf::config::SectionKeySpec>(specs.data(), specs.size()),
        prf::control::protocol::wire::AccessMode::ReadWrite,
        std::span<const prf::control::schema::FieldSpec>(kRuntimeFields.data(), kRuntimeFields.size())
    );
}

bool NprControlCommands::apply_set(const prf::control::Request& request, prf::control::ResponseWriter* const out_response) {
    return prf::control::apply_section_update_wire(request, request.path, out_response, config_section_);
}

}  // namespace npr::rf
