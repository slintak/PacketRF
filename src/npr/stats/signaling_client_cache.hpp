#pragma once

#include <atomic>
#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace npr::rf {

/// Cached WHO/neighbor view entry used for periodic observability logs.
///
/// The same structure is intentionally shared across slave and master roles.
/// It represents "what this modem currently knows about neighbors from WHO
/// signaling", not role-specific admission or scheduler state.
///
/// Field semantics are intentionally role-dependent:
/// - `rssi_ul` / `ber_ul` describe uplink quality as seen by the master. On the
///   master node they may be filled directly from local uplink observation and
///   later propagated to slaves through master-originated WHO broadcasts.
/// - `rssi_dl` / `ber_dl` describe downlink quality as reported by a client in
///   its self-WHO.
/// - `rssi_local` is a purely local observation made by the current modem from
///   packets sourced by that peer; it is useful for debugging interference and
///   overheard traffic and may differ from `rssi_ul` / `rssi_dl`.
/// - `timing_advance` is the master-side timing-advance estimate for that
///   client. On slave nodes it may remain unavailable when no master-provided
///   TA exists for the entry.
struct SignalingWhoEntry final {
    bool valid = false;
    uint8_t client_id = 0;
    char callsign[17]{};
    uint32_t ip_start = 0;
    uint32_t ip_size = 0;
    // Uplink RSSI/BER reported by master for this client (master perspective).
    bool rssi_ul_valid = false;
    uint8_t rssi_ul = 0;
    bool ber_ul_valid = false;
    uint16_t ber_ul = 0;
    bool ta_valid = false;
    int16_t timing_advance = 0;
    // Downlink RSSI/BER reported by the client in its self-WHO (client perspective).
    bool rssi_dl_valid = false;
    uint8_t rssi_dl = 0;
    bool ber_dl_valid = false;
    uint16_t ber_dl = 0;
    // RSSI measured locally by this modem from packets sourced by this client.
    bool rssi_local_valid = false;
    uint8_t rssi_local = 0;
    uint64_t last_seen_us = 0;
    uint64_t last_local_rssi_seen_us = 0;
};

/// Observability-only cache of signaling WHO data and local RSSI samples.
///
/// The cache is deliberately role-neutral:
/// - entries `0..6` represent NPR client IDs observed in WHO signaling,
/// - the final entry stores the broadcast/master WHO identity when present.
///
/// Future master implementation is expected to reuse this cache for neighbor
/// visibility instead of introducing a separate incompatible WHO model.
/// This cache must not be required for protocol correctness.
class SignalingClientCache final {
public:
    static constexpr size_t kMaxSlaveEntries = 7;
    static constexpr size_t kMasterEntryIndex = kMaxSlaveEntries;
    static constexpr size_t kMaxEntries = kMaxSlaveEntries + 1;

    /// Clears all cached entries and periodic log cadence state.
    void reset();
    /// Updates cache from one parsed WHO element.
    void update_who(
        uint8_t source_client_id,
        uint8_t who_client_id,
        const char* callsign,
        uint32_t ip_start,
        uint32_t ip_size,
        uint8_t rssi,
        uint16_t ber,
        int16_t timing_advance,
        uint64_t now_us
    );
    /// Refreshes identity fields (callsign/IP/timestamp) without altering cached radio metrics.
    ///
    /// Use this for periodic control-path refresh where no new measured WHO metrics are available.
    void upsert_identity(uint8_t who_client_id, const char* callsign, uint32_t ip_start, uint32_t ip_size, uint64_t now_us);
    /// Updates locally measured RSSI for source client.
    void update_local_rssi(uint8_t client_id, uint8_t rssi_local, uint64_t now_us);
    /// Updates uplink RSSI observed by the current node for an existing entry.
    ///
    /// In current PacketRF semantics this is primarily used by the master role,
    /// where every uplink frame from a client is a direct local observation of
    /// that client's uplink signal at the master.
    void update_uplink_rssi(uint8_t who_client_id, uint8_t rssi_ul);
    /// Updates cached timing-advance for one entry without changing WHO ownership semantics.
    void update_timing_advance(uint8_t who_client_id, int16_t timing_advance, uint64_t now_us);
    /// Invalidates one cached entry by WHO/client ID.
    void invalidate(uint8_t who_client_id);
    /// Drops entries that have not been refreshed within `max_age_us`.
    ///
    /// This is intentionally explicit instead of hidden in `snapshot()` so the
    /// caller keeps control over role-specific retention policy.
    void prune_stale(uint64_t now_us, uint64_t max_age_us);
    /// Emits periodic human-readable cache table to logger.
    void log_periodic(uint64_t now_us);
    /// Copies currently active WHO entries into caller buffer.
    /// @return number of copied active entries.
    size_t snapshot(SignalingWhoEntry* out_entries, size_t max_entries) const;

private:
    class SpinMutex final {
    public:
        void lock() {
            while (flag_.test_and_set(std::memory_order_acquire)) {
            }
        }

        void unlock() {
            flag_.clear(std::memory_order_release);
        }

    private:
        std::atomic_flag flag_ = ATOMIC_FLAG_INIT;
    };

    std::array<SignalingWhoEntry, kMaxEntries> entries_{};
    uint64_t last_periodic_log_us_ = 0;
    mutable SpinMutex mutex_{};
};

}  // namespace npr::rf
