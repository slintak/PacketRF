#include "net/usb/control_commands.hpp"

#include <array>
#include <string>
#include <string_view>

#include "control/config_helpers.hpp"
#include "control/errors.hpp"
#include "control/response_writer.hpp"
#include "control/schema.hpp"

namespace prf::net {

namespace {

constexpr std::array<const char*, 4> kTargets = {"status", "config", "counters", "set"};
constexpr std::array<prf::control::schema::FieldSpec, 14> kRuntimeFields{{
    {"usb_initialized", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"usb_ready", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"usb_link_up", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"netif_up", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"netif_link_up", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"ip", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"subnet_mask", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"gateway", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"dns_active", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"dns_server", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"rx_frames", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"tx_frames", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"rx_bytes", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
    {"tx_bytes", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
}};

}  // namespace

UsbControlCommands::UsbControlCommands(const IUsbNetifStatsSource& stats_source, cfg::UsbConfigSection& config_section, std::string iface_name)
    : stats_source_(stats_source),
      config_section_(config_section),
      iface_name_(std::move(iface_name)),
      prefix_path_("/interface/" + iface_name_ + "/"),
      read_targets_{{
          ReadTarget{"status", &UsbControlCommands::append_status},
          ReadTarget{"config", &UsbControlCommands::append_config},
          ReadTarget{"counters", &UsbControlCommands::append_counters},
          ReadTarget{"schema", &UsbControlCommands::append_schema},
      }},
      descriptors_{{
          prf::control::CommandDescriptor{
              prefix_path_.c_str(),
              prf::control::MatchMode::Prefix,
              prf::control::AuthPolicy::PublicRead,
              &UsbControlCommands::handle_interface,
              this,
          },
      }} {}

void UsbControlCommands::handle_interface(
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

    auto& self = *static_cast<UsbControlCommands*>(user_ctx);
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
        if (!self.apply_set(request, out_response) && out_response->ok()) {
            out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        }
        return;
    }
    const size_t target_pairs =
        target == "status"   ? UsbInterfaceStatsProvider::kStatusFieldCount :
        target == "counters" ? UsbInterfaceStatsProvider::kCountersFieldCount :
        target == "config"   ? self.config_section_.raw_view().key_specs().size() :
                               0u;
    if (target_pairs == 0u) {
        out_response->set_error(prf::control::ErrorCode::NotFound);
        return;
    }
    UsbInterfaceStatsProvider provider(self.stats_source_);
    if (!out_response->wire_begin_ok_response(prf::control::protocol::wire::Kind::Data, request.path, 1u) ||
        !out_response->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Values)) ||
        !out_response->wire_begin_map(3u + target_pairs) ||
        !out_response->wire_add_key_text("module") ||
        !out_response->wire_add_text("usb") ||
        !out_response->wire_add_key_text("iface") ||
        !out_response->wire_add_text(self.iface_name()) ||
        !out_response->wire_add_key_text("connected") ||
        !out_response->wire_add_bool(provider.connected())) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    if (self.dispatch_read_target(target, out_response)) {
        return;
    }

    out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
}

bool UsbControlCommands::dispatch_read_target(const std::string_view target, prf::control::ResponseWriter* const out_response) const {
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

bool UsbControlCommands::append_status(prf::control::ResponseWriter* const out) const {
    return out != nullptr && UsbInterfaceStatsProvider(stats_source_).append_target_wire_values("status", out);
}

bool UsbControlCommands::append_config(prf::control::ResponseWriter* const out) const {
    return prf::control::encode_section_wire_values(config_section_, out);
}

bool UsbControlCommands::append_counters(prf::control::ResponseWriter* const out) const {
    UsbInterfaceStatsProvider provider(stats_source_);
    return provider.append_target_wire_values("counters", out);
}

bool UsbControlCommands::append_schema(prf::control::ResponseWriter* const out) const {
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

bool UsbControlCommands::apply_set(const prf::control::Request& request, prf::control::ResponseWriter* const out_response) {
    return prf::control::apply_section_update_wire(request, request.path, out_response, config_section_);
}

}  // namespace prf::net
