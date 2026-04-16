#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "control/response_writer.hpp"
#include "npr/network_config.hpp"
#include "npr/runtime/runtime.hpp"
#include "npr/stats/npr_stats.hpp"
#include "npr/stats/signaling_client_cache.hpp"

namespace npr::rf {

/// Read-only observability contract consumed by NPR control adapters.
///
/// The interface lives in `src/npr/control/` because it serves the management
/// plane, not NPR protocol correctness. Implementations may adapt runtime state
/// or provide deterministic fake snapshots for host tests.
class INprStatsSource {
public:
    virtual ~INprStatsSource() = default;

    /// Returns current link status exposed to `/interface/<iface>/status`.
    virtual bool connected() const = 0;
    /// Copies flat diagnostics counters/timing ages.
    virtual bool diagnostics_snapshot(NprDiagnosticsSnapshot* out) const = 0;
    /// Copies current role-specific network snapshot when available.
    virtual bool network_config_snapshot(NprNetworkConfig* out) const = 0;
    /// Copies current WHO/neighbor cache snapshot and associated runtime time base.
    virtual size_t who_cache_snapshot(SignalingWhoEntry* out_entries, size_t max_entries, uint64_t* out_now_us) const = 0;
};

/// Runtime-backed implementation of the control-interface observability contract.
///
/// This adapter keeps `NprControlCommands` independent from `NprRuntime`
/// storage details while still allowing the scenario layer to bind the live
/// runtime as the data source for management/status requests.
class NprRuntimeStatsSource final : public INprStatsSource {
public:
    explicit NprRuntimeStatsSource(npr::rf::NprRuntime& runtime) : runtime_(runtime) {}

    bool connected() const override { return runtime_.link_connected(); }
    bool diagnostics_snapshot(NprDiagnosticsSnapshot* out) const override { return runtime_.diagnostics_snapshot(out); }
    bool network_config_snapshot(NprNetworkConfig* out) const override { return runtime_.network_config_snapshot(out); }
    size_t who_cache_snapshot(
        SignalingWhoEntry* out_entries,
        size_t max_entries,
        uint64_t* out_now_us
    ) const override {
        return runtime_.who_cache_snapshot(out_entries, max_entries, out_now_us);
    }

private:
    npr::rf::NprRuntime& runtime_;
};

/// NPR implementation of the generic interface-stats provider adapter.
///
/// The provider translates NPR runtime snapshots into the flat CBOR maps used
/// by the control interface under `/interface/<iface>/status`, `/counters`, and
/// `/neighbors`. It intentionally belongs to the control/integration layer,
/// because it is a presentation adapter over observability state.
class NprInterfaceStatsProvider final {
public:
    NprInterfaceStatsProvider(INprStatsSource& source, std::string iface_name);

    const char* iface_name() const;
    const char* module_name() const;
    bool connected() const;
    std::span<const char* const> targets() const;
    bool append_target_wire_values(std::string_view target, prf::control::ResponseWriter* out) const;
    size_t target_field_count(std::string_view target) const;

private:
    INprStatsSource& source_;
    std::string iface_name_{};
};

}  // namespace npr::rf
