#pragma once

#include <array>
#include <span>
#include <string>
#include <string_view>

#include "config/typed_section.hpp"
#include "control/command_descriptor.hpp"
#include "control/config_helpers.hpp"
#include "control/errors.hpp"
#include "control/response_writer.hpp"
#include "control/schema.hpp"
#include "net/eth/interface_stats_provider.hpp"
#include "net/parp/status.hpp"

namespace prf::net::eth {
/// @namespace prf::net::eth
/// @brief Generic Ethernet-like control adapters and runtime helpers.

/**
 * \brief Type-erased interface for Ethernet-like interface command adapters.
 *
 * Scenario composition can keep multiple interface handlers in one generic
 * container without branching on concrete section type (`UsbConfigSection`,
 * `EthConfigSection`, ...).
 */
class IEthernetControlCommands {
public:
    virtual ~IEthernetControlCommands() = default;
    virtual const char* iface_name() const = 0;
    virtual std::span<const prf::control::CommandDescriptor> descriptors() const = 0;
};

/**
 * \brief Generic control adapter for Ethernet-like interfaces.
 *
 * This class exposes `/interface/<iface>/{status,config,counters,schema,set}`
 * for any interface whose runtime follows `EthNetifRuntime` contracts.
 *
 * \tparam ConfigSectionT Typed config section (`UsbConfigSection`,
 *         `EthConfigSection`, ...).
 */
template <typename ConfigSectionT>
class EthernetControlCommands final : public IEthernetControlCommands {
public:
    /// Creates control command table for one Ethernet-like interface.
    EthernetControlCommands(
        const IEthNetifStatsSource& stats_source,
        ConfigSectionT& config_section,
        std::string iface_name,
        std::string module_name,
        const prf::net::parp::IParpStatusSource* parp_status_source = nullptr
    )
        : stats_source_(stats_source),
          config_section_(config_section),
          iface_name_(std::move(iface_name)),
          module_name_(std::move(module_name)),
          parp_status_source_(parp_status_source),
          prefix_path_("/interface/" + iface_name_ + "/"),
          read_targets_{
              ReadTarget{"status", &EthernetControlCommands::append_status},
              ReadTarget{"config", &EthernetControlCommands::append_config},
              ReadTarget{"counters", &EthernetControlCommands::append_counters},
              ReadTarget{"schema", &EthernetControlCommands::append_schema},
              ReadTarget{"parp", &EthernetControlCommands::append_parp},
          },
          descriptors_{
              prf::control::CommandDescriptor{
                  prefix_path_.c_str(),
                  prf::control::MatchMode::Prefix,
                  prf::control::AuthPolicy::PublicRead,
                  &EthernetControlCommands::handle_interface,
                  this,
              },
          } {}

    /// Returns interface identifier used in control path (`us0`, `et1`, ...).
    const char* iface_name() const override {
        return iface_name_.c_str();
    }

    /// Returns read-only view of command descriptors owned by this adapter.
    std::span<const prf::control::CommandDescriptor> descriptors() const override {
        return std::span<const prf::control::CommandDescriptor>(descriptors_.data(), descriptors_.size());
    }

private:
    struct ReadTarget final {
        std::string_view name;
        bool (EthernetControlCommands::*handler)(prf::control::ResponseWriter* out) const;
    };

    static void handle_interface(
        const prf::control::Request& request,
        prf::control::ResponseWriter* out_response,
        const prf::control::ControlServices&,
        void* user_ctx
    ) {
        if (out_response == nullptr || user_ctx == nullptr) {
            if (out_response != nullptr) {
                out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
            }
            return;
        }

        auto& self = *static_cast<EthernetControlCommands*>(user_ctx);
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
        EthInterfaceStatsProvider provider(self.stats_source_, self.iface_name_, self.module_name_);
        if (target == "set") {
            if (!request.signer_is_admin) {
                out_response->set_error(prf::control::ErrorCode::Unauthorized);
                return;
            }
            if (!self.apply_set(request, out_response) && out_response->ok()) {
                out_response->set_error(prf::control::ErrorCode::InvalidRequest);
                return;
            }
            return;
        }
        const size_t payload_pairs = self.read_target_payload_pairs(target);
        if (payload_pairs == 0u) {
            out_response->set_error(prf::control::ErrorCode::NotFound);
            return;
        }
        if (!out_response->wire_begin_ok_response(prf::control::protocol::wire::Kind::Data, request.path, 1u) ||
            !out_response->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Values)) ||
            !out_response->wire_begin_map(payload_pairs) ||
            !out_response->wire_add_key_text("module") ||
            !out_response->wire_add_text(self.module_name_.c_str()) ||
            !out_response->wire_add_key_text("iface") ||
            !out_response->wire_add_text(self.iface_name_.c_str()) ||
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

    size_t read_target_payload_pairs(const std::string_view target) const {
        if (target == "status") {
            return 3u + EthInterfaceStatsProvider::kStatusFieldCount;
        }
        if (target == "counters") {
            return 3u + EthInterfaceStatsProvider::kCountersFieldCount;
        }
        if (target == "config") {
            return 3u + config_section_.raw_view().key_specs().size();
        }
        if (target == "parp") {
            return 3u + kParpFieldCount;
        }
        return 0u;
    }

    bool dispatch_read_target(const std::string_view target, prf::control::ResponseWriter* const out_response) const {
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

    bool append_status(prf::control::ResponseWriter* const out) const {
        EthInterfaceStatsProvider provider(stats_source_, iface_name_, module_name_);
        return provider.append_target_wire_values("status", out);
    }

    bool append_config(prf::control::ResponseWriter* const out) const {
        return prf::control::encode_section_wire_values(config_section_, out);
    }

    bool append_counters(prf::control::ResponseWriter* const out) const {
        EthInterfaceStatsProvider provider(stats_source_, iface_name_, module_name_);
        return provider.append_target_wire_values("counters", out);
    }

    bool append_schema(prf::control::ResponseWriter* const out) const {
        if (out == nullptr) {
            return false;
        }
        static constexpr std::array<const char*, 5> kTargets = {"status", "config", "counters", "parp", "set"};
        static constexpr std::array<prf::control::schema::FieldSpec, 28> kRuntimeFields{{
            {"initialized", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"ready", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"link_up", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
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
            {"enabled", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"valid", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"mode", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"match", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"pool", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"target_interface", prf::control::protocol::wire::WireType::String, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"subnet_ip", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"subnet_mask", prf::control::protocol::wire::WireType::Ip4, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"requests_seen", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"replies_sent", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"replies_suppressed", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"match_hits", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"invalid_config_events", prf::control::protocol::wire::WireType::UInt64, prf::control::protocol::wire::AccessMode::ReadOnly},
            {"connected", prf::control::protocol::wire::WireType::Bool, prf::control::protocol::wire::AccessMode::ReadOnly},
        }};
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

    bool append_parp(prf::control::ResponseWriter* const out) const {
        if (out == nullptr) {
            return false;
        }
        prf::net::parp::ParpStatusSnapshot snapshot{};
        if (parp_status_source_ != nullptr && !parp_status_source_->status_snapshot(&snapshot)) {
            return false;
        }
        return out->wire_add_key_text("enabled") &&
               out->wire_add_bool(snapshot.enabled) &&
               out->wire_add_key_text("valid") &&
               out->wire_add_bool(snapshot.valid) &&
               out->wire_add_key_text("mode") &&
               out->wire_add_text(snapshot.mode) &&
               out->wire_add_key_text("match") &&
               out->wire_add_text(snapshot.match) &&
               out->wire_add_key_text("pool") &&
               out->wire_add_text(snapshot.pool.c_str()) &&
               out->wire_add_key_text("target_interface") &&
               out->wire_add_text(snapshot.target_interface.c_str()) &&
               out->wire_add_key_text("subnet_ip") &&
               out->wire_add_u64(snapshot.subnet_ip) &&
               out->wire_add_key_text("subnet_mask") &&
               out->wire_add_u64(snapshot.subnet_mask) &&
               out->wire_add_key_text("requests_seen") &&
               out->wire_add_u64(snapshot.requests_seen) &&
               out->wire_add_key_text("replies_sent") &&
               out->wire_add_u64(snapshot.replies_sent) &&
               out->wire_add_key_text("replies_suppressed") &&
               out->wire_add_u64(snapshot.replies_suppressed) &&
               out->wire_add_key_text("match_hits") &&
               out->wire_add_u64(snapshot.match_hits) &&
               out->wire_add_key_text("invalid_config_events") &&
               out->wire_add_u64(snapshot.invalid_config_events);
    }

    bool apply_set(const prf::control::Request& request, prf::control::ResponseWriter* const out_response) {
        return prf::control::apply_section_update_wire(request, request.path, out_response, config_section_);
    }

    const IEthNetifStatsSource& stats_source_;
    ConfigSectionT& config_section_;
    std::string iface_name_{};
    std::string module_name_{};
    const prf::net::parp::IParpStatusSource* parp_status_source_ = nullptr;
    std::string prefix_path_{};
    std::array<ReadTarget, 5> read_targets_{};
    std::array<prf::control::CommandDescriptor, 1> descriptors_{};
    static constexpr size_t kParpFieldCount = 13u;
};

}  // namespace prf::net::eth
