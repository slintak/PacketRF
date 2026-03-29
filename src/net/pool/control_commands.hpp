#pragma once

#include <array>
#include <span>
#include <string_view>

#include "control/command_descriptor.hpp"
#include "net/pool/pool_manager.hpp"

/// Control endpoints for IPv4 pool inspection and configuration.
///
/// The pool subsystem is exposed under `/ip/pool/...` so future IP-management
/// features such as DHCP can live next to it under the same `/ip/...` root.
/// This adapter keeps endpoint routing close to the pool module rather than
/// spreading pool-specific control code across generic control infrastructure.
namespace prf::net::pool {

/// Publishes pool management commands under `/ip/pool/...`.
///
/// Available endpoints:
/// @code
/// /ip/pool/list
/// /ip/pool/schema
/// /ip/pool/pool1/info
/// /ip/pool/pool1/config
/// /ip/pool/pool1/leases
/// /ip/pool/pool1/schema
/// /ip/pool/pool1/set
/// @endcode
///
/// Example:
/// @code
/// prf::net::pool::PoolControlCommands commands(pool_manager, sections);
/// exchange.set_commands(commands.descriptors());
/// @endcode
class PoolControlCommands final {
public:
    /// Creates the pool control adapter over scenario-owned pool sections.
    ///
    /// Both the pool manager and the section pointers must stay valid for the
    /// lifetime of this adapter.
    PoolControlCommands(Ipv4PoolManager& pool_manager, std::span<cfg::PoolConfigSection* const> pool_sections);

    /// Returns command descriptors to register in the shared control registry.
    std::span<const prf::control::CommandDescriptor> descriptors() const {
        return std::span<const prf::control::CommandDescriptor>(descriptors_.data(), descriptors_.size());
    }

private:
    /// Pair of target name and member callback used by `/ip/pool/<id>/<target>` dispatch.
    struct ReadTarget final {
        std::string_view name;
        bool (PoolControlCommands::*handler)(cfg::PoolConfigSection& section, prf::control::ResponseWriter* out) const;
    };

    /// Handles `/ip/pool/list` and emits one list envelope with pool summaries.
    static void handle_list(
        const prf::control::Request& request,
        prf::control::ResponseWriter* out_response,
        const prf::control::ControlServices& services,
        void* user_ctx
    );
    /// Handles `/ip/pool/schema` root schema catalog endpoint.
    static void handle_root_schema(
        const prf::control::Request& request,
        prf::control::ResponseWriter* out_response,
        const prf::control::ControlServices& services,
        void* user_ctx
    );
    /// Handles `/ip/pool/<id>/<target>` fan-out endpoint.
    static void handle_pool(
        const prf::control::Request& request,
        prf::control::ResponseWriter* out_response,
        const prf::control::ControlServices& services,
        void* user_ctx
    );

    /// Resolves one pool section by section name (`pool_id`).
    cfg::PoolConfigSection* find_section(std::string_view pool_id) const;
    /// Dispatches read-only per-pool targets (`info/config/leases/schema`).
    bool dispatch_read_target(cfg::PoolConfigSection& section, std::string_view target, prf::control::ResponseWriter* out_response) const;
    /// Encodes `/ip/pool/list` list payload.
    bool append_pool_list(prf::control::ResponseWriter* out_response) const;
    /// Encodes `/ip/pool/<id>/info` values payload.
    bool append_pool_info(cfg::PoolConfigSection& section, prf::control::ResponseWriter* out_response) const;
    /// Encodes `/ip/pool/<id>/config` values payload from config section keys.
    bool append_pool_config(cfg::PoolConfigSection& section, prf::control::ResponseWriter* out_response) const;
    /// Encodes `/ip/pool/<id>/leases` list payload from pool runtime allocations.
    bool append_pool_leases(cfg::PoolConfigSection& section, prf::control::ResponseWriter* out_response) const;
    /// Encodes `/ip/pool/<id>/schema` target schema.
    bool append_pool_schema(cfg::PoolConfigSection& section, prf::control::ResponseWriter* out_response) const;
    /// Encodes `/ip/pool/schema` root schema catalog.
    bool append_root_schema(prf::control::ResponseWriter* out_response) const;
    /// Applies `/ip/pool/<id>/set` request into section config and emits resulting values snapshot.
    bool apply_set(const prf::control::Request& request, cfg::PoolConfigSection& section, prf::control::ResponseWriter* out_response);

    Ipv4PoolManager& pool_manager_;
    std::span<cfg::PoolConfigSection* const> pool_sections_;
    std::array<ReadTarget, 4> read_targets_{};
    std::array<prf::control::CommandDescriptor, 3> descriptors_{};
};

}  // namespace prf::net::pool
