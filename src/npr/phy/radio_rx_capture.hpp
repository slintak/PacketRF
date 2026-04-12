#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "npr/stats/npr_stats.hpp"
#include "npr/phy/radio_profile_registry.hpp"
#include "npr/phy/si4463_device.hpp"

namespace npr::rf {

/// SI4463 RX capture helper that translates IRQ/FIFO state into packet callbacks.
///
/// Core idea:
/// - Keep ISR minimal: IRQ edge timestamp is captured by ISR and consumed later.
/// - Actual SPI/FIFO work stays in worker context (`capture()`), never in ISR.
/// - Capture path is resilient to missed edges by combining IRQ-edge hint with
///   periodic polling fallback.
/// - Packet timestamp can be derived either from `now_us` or from sync-top
///   reference (`now_us - rx_sync_to_top_us`), therefore consecutive packet
///   timestamps are not guaranteed to be strictly monotonic.
class RadioRxCapture final {
public:
    /// Callback invoked for each fully captured packet.
    using PacketCallback = void (*)(void* user_data, const uint8_t* packet, size_t packet_size, uint64_t packet_time_us, bool rssi_valid, uint8_t rssi);

    /// Capture operation status.
    enum class CaptureStatus : uint8_t {
        NoData = 0u,
        Captured,
        RadioError,
    };

    /// Resets capture state at runtime startup/recovery.
    void reset(uint64_t now_us, bool irq_pin_present);
    /// ISR hook: stores first pending NIRQ falling-edge timestamp for precise RX timing reference.
    /// Additional edges are coalesced until worker consumes the pending one.
    void notify_irq_edge(uint32_t edge_time_us32);
    /// Polls radio IRQ/FIFO and emits zero or more packets through callback.
    /// @return Capture status for current poll iteration.
    CaptureStatus capture(
        Si4463Device& radio,
        const RadioProfile& profile,
        NprDiagnostics& diagnostics,
        uint64_t now_us,
        PacketCallback callback,
        void* user_data
    );

private:
    bool irq_pin_present_ = false;
    uint64_t last_irq_forced_poll_us_ = 0;
    uint64_t last_sync_irq_us_ = 0;
    uint64_t last_sync_reference_us_ = 0;
    bool sync_reference_valid_ = false;
    std::atomic_uint32_t last_irq_edge_us32_{0u};
    std::atomic_bool irq_edge_pending_{false};
};

}  // namespace npr::rf
