#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include "net/pool/pool_manager.hpp"
#include "npr/config.hpp"
#include "system/task_health.hpp"

namespace npr::rf {

struct Si4463Hal;
struct NprNetworkConfig;
struct NprDiagnosticsSnapshot;
struct RadioProfile;
class NprDiagnostics;
struct SignalingWhoEntry;

/// NPR runtime orchestrator singleton.
///
/// Runtime owns only common queue boundaries, PHY orchestration, and shared
/// diagnostics. Role-specific connection/admission/allocation state lives in
/// the selected MAC engine implementation.
class NprRuntime final {
public:
    /// Returns process-wide singleton instance.
    static NprRuntime& instance();

    /// Initializes NPR stack for provided NPR config section and bound radio HAL pins/bus.
    /// @return `true` when runtime is initialized and ready for `radio_worker()`.
    bool init(npr::cfg::NprConfigSection& config, const Si4463Hal& radio_hal);
    /// Injects optional heartbeat sink used by watchdog health gating.
    void set_task_heartbeat_sink(
        prf::system::ITaskHeartbeatSink* task_heartbeat_sink,
        prf::system::TaskHealthTaskId task_id
    );
    /// Injects optional source/sink used by slave role to publish learned IPv4 pools.
    void set_pool_source_sink(prf::net::pool::IPoolSourceSink* pool_source_sink);
    /// Injects optional pool manager used by master role for committed IP allocations.
    void set_pool_manager(prf::net::pool::Ipv4PoolManager* pool_manager);
    /// Executes one worker-loop iteration (RX capture, MAC planning, TX execution).
    void radio_worker();
    /// Returns current link state reported by active MAC role.
    bool link_connected() const;
    /// Copies current role-specific network configuration snapshot.
    ///
    /// With current slave implementation this is CONNECT_ACK-derived NPR-side
    /// addressing learned from master. Runtime forwards the snapshot but does
    /// not own or interpret the role-specific state internally.
    /// @param out Output config pointer.
    /// @return `true` when snapshot was available.
    bool network_config_snapshot(NprNetworkConfig* out) const;
    /// Enqueues one host IPv4 packet for uplink segmentation/transmit.
    /// @return `true` when enqueued, `false` when queue is full/invalid args.
    bool enqueue_ipv4_uplink(const uint8_t* packet, size_t packet_size);
    /// Dequeues one fully reassembled downlink IPv4 packet.
    /// @return `true` when packet was dequeued.
    bool dequeue_ipv4_downlink(uint8_t* out, size_t out_capacity, size_t* out_size);

    /// Active radio profile selected at init time.
    const RadioProfile* active_profile() const;
    /// Diagnostics counter object shared by MAC/PHY.
    NprDiagnostics& diagnostics();
    /// Copies current diagnostics snapshot.
    bool diagnostics_snapshot(NprDiagnosticsSnapshot* out) const;
    /// Copies active WHO/neighbor cache entries and current runtime time base.
    ///
    /// This is an observability API shared by all NPR roles. It intentionally
    /// exposes a role-neutral snapshot rather than role-specific MAC internals.
    size_t who_cache_snapshot(SignalingWhoEntry* out_entries, size_t max_entries, uint64_t* out_now_us) const;

private:
    NprRuntime();
    ~NprRuntime();
    NprRuntime(const NprRuntime&) = delete;
    NprRuntime& operator=(const NprRuntime&) = delete;

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace npr::rf
