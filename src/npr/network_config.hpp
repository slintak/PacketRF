#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "npr/protocol.hpp"

namespace npr::rf {

/// Slave-side NPR network parameters learned from CONNECT_ACK payload.
///
/// This structure represents role-specific MAC state, not generic runtime
/// orchestration state. Current slave implementation learns it from master
/// signaling and exposes it via snapshot APIs for network bridge/status code.
/// Future master role is expected to use its own locally configured interface
/// state instead of reusing this CONNECT_ACK-derived model.
struct NprNetworkConfig final {
    /// Result of parsing/applying one CONNECT_ACK payload.
    struct ConnectAckApplyResult final {
        /// CONNECT_ACK payload format was valid and decoded.
        bool parsed = false;
        /// At least one effective field changed compared to current config.
        bool changed = false;
    };

    /// `true` once configuration was successfully populated from master.
    bool valid = false;
    /// Assigned client id (or discovery id while unassigned).
    uint8_t client_id = protocol::kDiscoveryClientId;
    /// First IPv4 address in assigned pool (network byte order encoded as u32).
    uint32_t ip_start = 0;
    /// Number of IPv4 addresses assigned to client.
    uint32_t ip_size = 0;
    /// Raw 16-byte master callsign field.
    std::array<uint8_t, 16> master_callsign_field{};
    /// Local modem IP computed from allocation.
    uint32_t modem_ip = 0;
    uint32_t subnet_mask = 0;
    bool default_route_active = false;
    uint32_t default_route = 0;
    bool dns_active = false;
    uint32_t dns_value = 0;
    /// Timestamp of last accepted update.
    uint64_t updated_at_us = 0;
    /// Monotonic revision incremented on each effective change.
    uint32_t revision = 0;

    /// Clears the configuration to initial discovery state.
    void clear();
    /// Parses CONNECT_ACK payload and updates network fields.
    /// @param data Raw signaling payload starting at CONNECT_ACK body.
    /// @param len Payload length in bytes.
    /// @param now_us Current monotonic time.
    /// @return Parse and change status.
    ConnectAckApplyResult apply_connect_ack_payload(const uint8_t* data, size_t len, uint64_t now_us);
    /// Converts stored master callsign field to printable text.
    /// @param out_display Output text buffer.
    /// @param out_size Capacity of @p out_display.
    /// @return `true` when output was produced.
    bool master_callsign_display(char* out_display, size_t out_size) const;
};

}  // namespace npr::rf
