#pragma once

#include <array>
#include <span>
#include <string_view>

#include "control/command_descriptor.hpp"
#include "net/dhcps/dhcp_server.hpp"

namespace prf::net::dhcps {

/// Control adapter exposing DHCP server configuration and lease state.
///
/// The command family is rooted under `/ip/dhcps` and keeps DHCP-specific
/// control logic inside the DHCP module rather than in generic control code.
class DhcpServerControlCommands final {
public:
    /// Creates command adapter over caller-owned DHCP manager and config sections.
    DhcpServerControlCommands(DhcpServerManager& manager, std::span<cfg::DhcpServerConfigSection* const> sections);

    /// Returns static command descriptors registered by this module.
    std::span<const prf::control::CommandDescriptor> descriptors() const {
        return std::span<const prf::control::CommandDescriptor>(descriptors_.data(), descriptors_.size());
    }

private:
    /// Pair of target name and member callback used by `/ip/dhcps/<id>/<target>` dispatch.
    struct ReadTarget final {
        std::string_view name;
        bool (DhcpServerControlCommands::*handler)(cfg::DhcpServerConfigSection& section, prf::control::ResponseWriter* out) const;
    };

    /// Handles `/ip/dhcps/list` and emits one list envelope with server summaries.
    static void handle_list(
        const prf::control::Request& request,
        prf::control::ResponseWriter* out_response,
        const prf::control::ControlServices& services,
        void* user_ctx
    );
    /// Handles `/ip/dhcps/schema` root schema catalog endpoint.
    static void handle_root_schema(
        const prf::control::Request& request,
        prf::control::ResponseWriter* out_response,
        const prf::control::ControlServices& services,
        void* user_ctx
    );
    /// Handles `/ip/dhcps/<id>/<target>` fan-out endpoint.
    static void handle_server(
        const prf::control::Request& request,
        prf::control::ResponseWriter* out_response,
        const prf::control::ControlServices& services,
        void* user_ctx
    );

    /// Resolves one DHCP server section by section name (`server_id`).
    cfg::DhcpServerConfigSection* find_section(std::string_view server_id) const;
    /// Dispatches read-only per-server targets (`info/config/leases/schema`).
    bool dispatch_read_target(cfg::DhcpServerConfigSection& section, std::string_view target, prf::control::ResponseWriter* out) const;
    /// Encodes `/ip/dhcps/list` list payload.
    bool append_list(prf::control::ResponseWriter* out) const;
    /// Encodes `/ip/dhcps/<id>/info` values payload from runtime status snapshot.
    bool append_info(cfg::DhcpServerConfigSection& section, prf::control::ResponseWriter* out) const;
    /// Encodes `/ip/dhcps/<id>/config` values payload from config section keys.
    bool append_config(cfg::DhcpServerConfigSection& section, prf::control::ResponseWriter* out) const;
    /// Encodes `/ip/dhcps/<id>/leases` list payload from active lease view.
    bool append_leases(cfg::DhcpServerConfigSection& section, prf::control::ResponseWriter* out) const;
    /// Encodes `/ip/dhcps/<id>/schema` target schema.
    bool append_schema(cfg::DhcpServerConfigSection& section, prf::control::ResponseWriter* out) const;
    /// Encodes `/ip/dhcps/schema` root schema catalog.
    bool append_root_schema(prf::control::ResponseWriter* out) const;
    /// Applies `/ip/dhcps/<id>/set` request into section config and emits resulting values snapshot.
    bool apply_set(const prf::control::Request& request, cfg::DhcpServerConfigSection& section, prf::control::ResponseWriter* out);

    DhcpServerManager& manager_;
    std::span<cfg::DhcpServerConfigSection* const> sections_;
    std::array<ReadTarget, 4> read_targets_{};
    std::array<prf::control::CommandDescriptor, 3> descriptors_{};
};

}  // namespace prf::net::dhcps
