#include "npr/mac/slave_connection_fsm.hpp"

namespace {

constexpr uint64_t kUsPerSec = 1'000'000ull;
constexpr uint64_t kIntervalTryingUs = 6ull * kUsPerSec;
constexpr uint64_t kIntervalRejectedUs = 30ull * kUsPerSec;
constexpr uint64_t kIntervalConnectedUs = 10ull * kUsPerSec;
constexpr uint64_t kIntervalConnectedMissingAckUs = 2ull * kUsPerSec;
constexpr uint64_t kIntervalDisconnectingUs = 6ull * kUsPerSec;
constexpr uint64_t kConnectionTimeoutUs = 20ull * kUsPerSec;
constexpr uint64_t kAckMissingThresholdUs = 10ull * kUsPerSec;

}  // namespace

namespace npr::rf {

uint64_t SlaveConnectionFsm::rejected_retry_interval_us(const uint8_t reason) {
    switch (reason) {
        case npr::protocol::nack_reason::kNotEnoughIps:
        case npr::protocol::nack_reason::kMaxClientsReached:
            return kIntervalRejectedUs;
        default:
            // Unknown reason code: fall back to "trying" cadence.
            return kIntervalTryingUs;
    }
}

void SlaveConnectionFsm::reset(const uint64_t now_us) {
    state_ = State::Trying;
    client_id_ = npr::protocol::kDiscoveryClientId;
    last_reject_reason_ = 0;
    rejected_retry_interval_us_ = kIntervalRejectedUs;
    last_connect_req_tx_us_ = now_us;
    last_connect_ack_rx_us_ = now_us;
}

void SlaveConnectionFsm::on_connect_ack(const uint8_t assigned_client_id, const uint64_t now_us) {
    state_ = State::Connected;
    client_id_ = static_cast<uint8_t>(assigned_client_id & npr::protocol::kClientIdMask);
    last_connect_ack_rx_us_ = now_us;
    last_connect_req_tx_us_ = now_us;
    last_reject_reason_ = 0;
    rejected_retry_interval_us_ = kIntervalRejectedUs;
}

void SlaveConnectionFsm::on_connect_nack(const uint8_t reason, const uint64_t now_us) {
    const uint64_t retry_interval_us = rejected_retry_interval_us(reason);
    state_ = (retry_interval_us == kIntervalRejectedUs) ? State::Rejected : State::Trying;
    client_id_ = npr::protocol::kDiscoveryClientId;
    last_reject_reason_ = reason;
    rejected_retry_interval_us_ = retry_interval_us;
    last_connect_req_tx_us_ = now_us;
}

void SlaveConnectionFsm::request_disconnect(const uint64_t now_us) {
    if (state_ != State::Connected) {
        return;
    }
    state_ = State::Disconnecting;
    last_connect_req_tx_us_ = now_us;
}

void SlaveConnectionFsm::on_disconnect_request(const uint64_t now_us) {
    on_disconnect_ack(now_us);
}

void SlaveConnectionFsm::on_disconnect_ack(const uint64_t now_us) {
    state_ = State::Trying;
    client_id_ = npr::protocol::kDiscoveryClientId;
    last_reject_reason_ = 0;
    rejected_retry_interval_us_ = kIntervalRejectedUs;
    last_connect_req_tx_us_ = now_us;
    last_connect_ack_rx_us_ = now_us;
}

bool SlaveConnectionFsm::should_send_connect_req(const uint64_t now_us) const {
    uint64_t interval_us = kIntervalTryingUs;
    switch (state_) {
        case State::Trying:
            interval_us = kIntervalTryingUs;
            break;
        case State::Rejected:
            interval_us = rejected_retry_interval_us_;
            break;
        case State::Connected:
            if ((now_us - last_connect_ack_rx_us_) > kAckMissingThresholdUs) {
                interval_us = kIntervalConnectedMissingAckUs;
            } else {
                interval_us = kIntervalConnectedUs;
            }
            break;
        case State::Disconnecting:
            return false;
    }
    return (now_us - last_connect_req_tx_us_) >= interval_us;
}

bool SlaveConnectionFsm::should_send_disconnect_req(const uint64_t now_us) const {
    if (state_ != State::Disconnecting) {
        return false;
    }
    return (now_us - last_connect_req_tx_us_) >= kIntervalDisconnectingUs;
}

void SlaveConnectionFsm::mark_connect_req_sent(const uint64_t now_us) {
    last_connect_req_tx_us_ = now_us;
}

void SlaveConnectionFsm::mark_disconnect_req_sent(const uint64_t now_us) {
    last_connect_req_tx_us_ = now_us;
}

void SlaveConnectionFsm::periodic(const uint64_t now_us) {
    if (state_ == State::Connected && (now_us - last_connect_ack_rx_us_) > kConnectionTimeoutUs) {
        state_ = State::Trying;
        client_id_ = npr::protocol::kDiscoveryClientId;
        last_connect_req_tx_us_ = now_us;
    }
}

SlaveConnectionFsm::State SlaveConnectionFsm::state() const {
    return state_;
}

uint8_t SlaveConnectionFsm::client_id() const {
    return client_id_;
}

uint8_t SlaveConnectionFsm::last_reject_reason() const {
    return last_reject_reason_;
}

bool SlaveConnectionFsm::connected() const {
    return state_ == State::Connected;
}

bool SlaveConnectionFsm::disconnecting() const {
    return state_ == State::Disconnecting;
}

uint64_t SlaveConnectionFsm::last_ack_age_us(const uint64_t now_us) const {
    return now_us - last_connect_ack_rx_us_;
}

}  // namespace npr::rf
