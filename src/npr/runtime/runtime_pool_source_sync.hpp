#pragma once

#include "npr/mac/mac_engine.hpp"
#include "npr/runtime/pool_source_sync.hpp"

namespace npr::rf::detail {

/// Applies runtime-visible PHY/MAC state to pool source publication.
///
/// This keeps the runtime edge explicit and testable: PHY readiness gates the
/// source snapshot before MAC-owned network configuration is consulted.
///
/// @param sink Pool source sink owned by network/runtime integration.
/// @param phy_ready `true` when current worker iteration has usable PHY state.
/// @param mac_engine Active MAC engine used to fetch current snapshot.
/// @param state Mutable publication state cache.
inline void sync_pool_source_snapshot_from_runtime(
    prf::net::pool::IPoolSourceSink* const sink,
    const bool phy_ready,
    const IMacEngine* const mac_engine,
    PoolSourcePublishState* const state
) {
    NprNetworkConfig network_config{};
    const bool snapshot_valid = phy_ready && mac_engine != nullptr && mac_engine->network_config_snapshot(&network_config);
    sync_pool_source_snapshot(sink, phy_ready, snapshot_valid, network_config, state);
}

/// Synchronizes pool source state after one PHY iteration and tells runtime
/// whether the current worker cycle can continue into MAC/TX processing.
///
/// This is the runtime-facing helper used by `NprRuntime::radio_worker()` to
/// make the `!phy_ready -> clear source -> stop worker cycle` edge explicit.
///
/// @return `true` when the caller may continue with the rest of the worker cycle.
inline bool finalize_pool_source_after_phy_iteration(
    prf::net::pool::IPoolSourceSink* const sink,
    const bool phy_ready,
    const IMacEngine* const mac_engine,
    PoolSourcePublishState* const state
) {
    sync_pool_source_snapshot_from_runtime(sink, phy_ready, mac_engine, state);
    return phy_ready;
}

}  // namespace npr::rf::detail
