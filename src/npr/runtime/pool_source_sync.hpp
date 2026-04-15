#pragma once

#include <cstdint>

#include "net/pool/pool_manager.hpp"
#include "npr/network_config.hpp"

/// Small helpers that translate NPR runtime link state into pool-source
/// publication events.
///
/// These helpers intentionally stay separate from `NprRuntime` so their
/// decision logic can be tested without full PHY or FreeRTOS setup.
namespace npr::rf::detail {

/// Tracks what source snapshot revision has already been published to the pool sink.
struct PoolSourcePublishState final {
    /// `true` when a source snapshot is currently considered published.
    bool published = false;
    /// Last published source revision.
    uint32_t revision = 0u;
};

/// Synchronizes one NPR-side network snapshot into the pool source sink.
///
/// The helper publishes only when `phy_ready` and `snapshot_valid` are both
/// true. Otherwise it clears a previously published source.
///
/// Example:
/// @code
/// npr::rf::detail::PoolSourcePublishState state{};
/// npr::rf::NprNetworkConfig cfg{};
/// cfg.valid = true;
/// cfg.revision = 3u;
/// npr::rf::detail::sync_pool_source_snapshot(sink, true, true, cfg, &state);
/// @endcode
///
/// @param sink Pool source sink to notify.
/// @param phy_ready `true` when PHY/radio path is currently usable.
/// @param snapshot_valid `true` when `network_config` contains an up-to-date snapshot.
/// @param network_config Current NPR network configuration.
/// @param state Mutable publication state cache.
void sync_pool_source_snapshot(
    prf::net::pool::IPoolSourceSink* sink,
    bool phy_ready,
    bool snapshot_valid,
    const NprNetworkConfig& network_config,
    PoolSourcePublishState* state
);

}  // namespace npr::rf::detail
