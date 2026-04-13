#pragma once

#include <cstdint>

#include "npr/protocol.hpp"

namespace npr::rf {

/// Slave connection finite-state machine for signaling CONNECT lifecycle.
class SlaveConnectionFsm final {
public:
    /// High-level connection states observed by MAC planner.
    enum class State : uint8_t {
        Trying = 1,
        Connected = 2,
        Rejected = 3,
        Disconnecting = 4,
    };

    /// Resets FSM to discovery/trying state.
    void reset(uint64_t now_us);
    /// Handles accepted CONNECT_ACK.
    void on_connect_ack(uint8_t assigned_client_id, uint64_t now_us);
    /// Handles CONNECT_NACK and applies reason-specific retry backoff.
    void on_connect_nack(uint8_t reason, uint64_t now_us);
    /// Starts explicit disconnect handshake from connected state.
    void request_disconnect(uint64_t now_us);
    /// Handles master-initiated disconnect request and drops back to discovery.
    void on_disconnect_request(uint64_t now_us);
    /// Handles accepted DISCONNECT_ACK.
    void on_disconnect_ack(uint64_t now_us);
    /// Returns whether CONNECT_REQ should be transmitted at `now_us`.
    bool should_send_connect_req(uint64_t now_us) const;
    /// Returns whether DISCONNECT_REQ should be transmitted at `now_us`.
    bool should_send_disconnect_req(uint64_t now_us) const;
    /// Marks CONNECT_REQ as sent to enforce request cadence.
    void mark_connect_req_sent(uint64_t now_us);
    /// Marks DISCONNECT_REQ as sent to enforce request cadence.
    void mark_disconnect_req_sent(uint64_t now_us);
    /// Performs time-based maintenance transitions.
    void periodic(uint64_t now_us);

    /// Current FSM state.
    State state() const;
    /// Current local client id.
    uint8_t client_id() const;
    /// Last reject reason code received from master.
    uint8_t last_reject_reason() const;
    /// `true` when connected and client id is assigned.
    bool connected() const;
    /// `true` when explicit disconnect handshake is in progress.
    bool disconnecting() const;
    /// Age of last ACK sample (or UINT64_MAX-equivalent behavior in implementation).
    uint64_t last_ack_age_us(uint64_t now_us) const;

private:
    static uint64_t rejected_retry_interval_us(uint8_t reason);

private:
    State state_ = State::Trying;
    uint8_t client_id_ = protocol::kDiscoveryClientId;
    uint8_t last_reject_reason_ = 0;
    uint64_t rejected_retry_interval_us_ = 0;
    uint64_t last_connect_req_tx_us_ = 0;
    uint64_t last_connect_ack_rx_us_ = 0;
};

}  // namespace npr::rf
