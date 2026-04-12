#include "npr/phy/radio_rx_capture.hpp"

#include <array>

#include "hal/time.hpp"

namespace {

constexpr uint64_t kMaxSyncToPacketLagUs = 20'000ull;
constexpr uint64_t kForcedInterruptPollUs = 2'000ull;
constexpr uint64_t kPostIrqCaptureDrainWindowUs = 2'000ull;
constexpr uint32_t kPostIrqCaptureSleepUs = 100u;
// Reject stale IRQ edge timestamps. Edge-to-service latency in normal operation
// should be low (sub-millisecond); values above this are likely unrelated edges.
constexpr uint32_t kMaxSyncEdgeLagForReferenceUs = 4'000u;
constexpr size_t kFrrLatchedRssiIndex = 2u;  // FRR-C (profiles: A=0x04, B=0x06, C=0x0A, D=0x09)

uint64_t extend_us32_to_us64_near(const uint32_t low32, const uint64_t ref_us64) {
    uint64_t candidate = (ref_us64 & 0xFFFFFFFF00000000ull) | static_cast<uint64_t>(low32);
    if (candidate > ref_us64 && (candidate - ref_us64) > 0x80000000ull) {
        candidate -= (1ull << 32u);
    } else if (ref_us64 > candidate && (ref_us64 - candidate) > 0x80000000ull) {
        candidate += (1ull << 32u);
    }
    return candidate;
}

uint64_t elapsed_us_saturated(const uint64_t now_us, const uint64_t then_us) {
    return (now_us >= then_us) ? (now_us - then_us) : 0ull;
}

}  // namespace

namespace npr::rf {

void RadioRxCapture::reset(const uint64_t now_us, const bool irq_pin_present) {
    irq_pin_present_ = irq_pin_present;
    last_irq_forced_poll_us_ = now_us;
    last_sync_irq_us_ = 0u;
    last_sync_reference_us_ = 0u;
    sync_reference_valid_ = false;
    last_irq_edge_us32_.store(static_cast<uint32_t>(now_us & 0xFFFFFFFFu), std::memory_order_relaxed);
    irq_edge_pending_.store(false, std::memory_order_relaxed);
}

void RadioRxCapture::notify_irq_edge(const uint32_t edge_time_us32) {
    if (irq_edge_pending_.load(std::memory_order_acquire)) {
        return;
    }
    last_irq_edge_us32_.store(edge_time_us32, std::memory_order_release);
    irq_edge_pending_.store(true, std::memory_order_release);
}

RadioRxCapture::CaptureStatus RadioRxCapture::capture(
    Si4463Device& radio,
    const RadioProfile& profile,
    NprDiagnostics& diagnostics,
    const uint64_t now_us,
    const PacketCallback callback,
    void* const user_data
) {
    if (callback == nullptr) {
        return CaptureStatus::NoData;
    }

    if (irq_pin_present_) {
        const bool irq_active = radio.poll_irq_line_active();
        if (irq_active) {
            diagnostics.increment_irq_event();
        } else if (elapsed_us_saturated(now_us, last_irq_forced_poll_us_) < kForcedInterruptPollUs) {
            return CaptureStatus::NoData;
        }
        last_irq_forced_poll_us_ = now_us;
    }

    uint64_t irq_reference_us = now_us;
    bool irq_edge_used = false;
    if (irq_edge_pending_.exchange(false, std::memory_order_acq_rel)) {
        const uint32_t edge_us32 = last_irq_edge_us32_.load(std::memory_order_acquire);
        irq_reference_us = extend_us32_to_us64_near(edge_us32, now_us);
        irq_edge_used = true;
    }

    // Keep FRR snapshot before GET_INT_STATUS clear.
    //
    // Why this order matters:
    // - SI4463 exposes pending PH/MODEM bits and latched RSSI through FRR.
    // - GET_INT_STATUS acknowledges/clears pending interrupt groups.
    // - If we clear first and read FRR later, RSSI can be lost (reported as 0),
    //   which propagates as missing RSSI in WHO/neighbors (n/a fields).
    std::array<uint8_t, 4> frr_snapshot{};
    const bool frr_snapshot_ok = radio.read_fast_response(frr_snapshot.data());
    uint8_t ph = frr_snapshot_ok ? frr_snapshot[0] : 0u;
    uint8_t modem = frr_snapshot_ok ? frr_snapshot[1] : 0u;
    uint8_t chip = 0u;
    bool local_rssi_valid = false;
    uint8_t local_rssi = 0u;
    if ((modem & 0x01u) != 0u && frr_snapshot_ok && frr_snapshot[kFrrLatchedRssiIndex] != 0u) {
        local_rssi = frr_snapshot[kFrrLatchedRssiIndex];
        local_rssi_valid = true;
    }

    uint8_t ph_clear = 0u;
    uint8_t modem_clear = 0u;
    // This call is still required to acknowledge/clear IRQ state in SI4463.
    // We merge its bits with the FRR snapshot so edge timing and packet-path
    // logic can use a consistent view of this capture cycle.
    if (!radio.read_interrupt_status(&ph_clear, &modem_clear, &chip)) {
        return CaptureStatus::RadioError;
    }
    ph |= ph_clear;
    modem |= modem_clear;
    (void)chip;

    if ((modem & 0x01u) != 0u) {
        uint64_t sync_irq_us = now_us;
        if (irq_edge_used) {
            const uint32_t sync_edge_lag_us = static_cast<uint32_t>(elapsed_us_saturated(now_us, irq_reference_us));
            if (sync_edge_lag_us <= kMaxSyncEdgeLagForReferenceUs) {
                sync_irq_us = irq_reference_us;
            }
        }
        last_sync_irq_us_ = sync_irq_us;
        const uint64_t sync_to_top = static_cast<uint64_t>(profile.rx_sync_to_top_us);
        last_sync_reference_us_ = (sync_irq_us > sync_to_top) ? (sync_irq_us - sync_to_top) : sync_irq_us;
        sync_reference_valid_ = true;
        prf::hal::time::sleep_us(10);
        std::array<uint8_t, 4> frr{};
        if (radio.read_fast_response(frr.data()) && frr[kFrrLatchedRssiIndex] != 0u) {
            local_rssi = frr[kFrrLatchedRssiIndex];
            local_rssi_valid = true;
        }
    }

    if (ph == 0u && modem == 0u) {
        diagnostics.increment_irq_empty();
        return CaptureStatus::NoData;
    }
    diagnostics.increment_irq_serviced();

    if ((ph & 0x10u) == 0u && (ph & 0x01u) == 0u) {
        return CaptureStatus::NoData;
    }

    // Packet timestamp used by upper layers:
    // - default: raw IRQ service time (`now_us`),
    // - when sync IRQ was seen recently: back-project to TDMA reference
    //   (`now_us - rx_sync_to_top_us`) for better slot-edge precision.
    // This can make consecutive packet timestamps non-monotonic even though
    // the system clock itself is monotonic.
    uint64_t packet_time_us = now_us;
    if (sync_reference_valid_ && elapsed_us_saturated(now_us, last_sync_irq_us_) <= kMaxSyncToPacketLagUs) {
        packet_time_us = last_sync_reference_us_;
        sync_reference_valid_ = false;
    }

    if (!local_rssi_valid) {
        std::array<uint8_t, 4> frr{};
        if (radio.read_fast_response(frr.data()) && frr[kFrrLatchedRssiIndex] != 0u) {
            local_rssi = frr[kFrrLatchedRssiIndex];
            local_rssi_valid = true;
        }
    }

    std::array<uint8_t, 384u> packet{};
    size_t packet_size = 0u;
    bool captured_any = false;
    const uint64_t drain_deadline_us = now_us + kPostIrqCaptureDrainWindowUs;
    for (;;) {
        if (radio.read_rx_packet(packet.data(), packet.size(), &packet_size)) {
            captured_any = true;
            callback(user_data, packet.data(), packet_size, packet_time_us, local_rssi_valid, local_rssi);
            continue;
        }
        if (!radio.rx_assembly_pending()) {
            break;
        }
        if (prf::hal::time::now_us() >= drain_deadline_us) {
            break;
        }
        prf::hal::time::sleep_us(kPostIrqCaptureSleepUs);
    }
    return captured_any ? CaptureStatus::Captured : CaptureStatus::NoData;
}

}  // namespace npr::rf
