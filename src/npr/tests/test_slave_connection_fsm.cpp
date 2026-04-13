#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "npr/protocol.hpp"
#include "npr/mac/slave_connection_fsm.hpp"

namespace {
constexpr uint64_t kUsPerSec = 1'000'000ull;
}

TEST_CASE("slave_connection_fsm.initial_trying_cadence") {
    npr::rf::SlaveConnectionFsm fsm{};
    fsm.reset(0u);
    REQUIRE(fsm.state() == npr::rf::SlaveConnectionFsm::State::Trying);
    REQUIRE(fsm.client_id() == npr::protocol::kDiscoveryClientId);
    REQUIRE(!fsm.should_send_connect_req(0u));
    REQUIRE(!fsm.should_send_connect_req(6u * kUsPerSec - 1u));
    REQUIRE(fsm.should_send_connect_req(6u * kUsPerSec));
}

TEST_CASE("slave_connection_fsm.connected_keepalive_and_timeout") {
    npr::rf::SlaveConnectionFsm fsm{};
    fsm.reset(0u);
    fsm.on_connect_ack(0x85u, 6u * kUsPerSec);
    REQUIRE(fsm.connected());
    REQUIRE(fsm.client_id() == 0x05u);
    REQUIRE(!fsm.should_send_connect_req(15u * kUsPerSec - 1u));
    REQUIRE(fsm.should_send_connect_req(16u * kUsPerSec));

    fsm.mark_connect_req_sent(16u * kUsPerSec);
    REQUIRE(!fsm.should_send_connect_req(17u * kUsPerSec));
    REQUIRE(fsm.should_send_connect_req(18u * kUsPerSec + 1u));

    fsm.periodic(26u * kUsPerSec + 1u);
    REQUIRE(fsm.state() == npr::rf::SlaveConnectionFsm::State::Trying);
    REQUIRE(fsm.client_id() == npr::protocol::kDiscoveryClientId);
}

TEST_CASE("slave_connection_fsm.nack_reason_policy") {
    npr::rf::SlaveConnectionFsm fsm{};
    fsm.reset(0u);

    fsm.on_connect_nack(npr::protocol::nack_reason::kMaxClientsReached, 1u * kUsPerSec);
    REQUIRE(fsm.state() == npr::rf::SlaveConnectionFsm::State::Rejected);
    REQUIRE(!fsm.should_send_connect_req(31u * kUsPerSec - 1u));
    REQUIRE(fsm.should_send_connect_req(31u * kUsPerSec));
    REQUIRE(fsm.last_reject_reason() == npr::protocol::nack_reason::kMaxClientsReached);

    fsm.on_connect_nack(0x55u, 50u * kUsPerSec);
    REQUIRE(fsm.state() == npr::rf::SlaveConnectionFsm::State::Trying);
    REQUIRE(!fsm.should_send_connect_req(56u * kUsPerSec - 1u));
    REQUIRE(fsm.should_send_connect_req(56u * kUsPerSec));
    REQUIRE(fsm.last_reject_reason() == 0x55u);
}

TEST_CASE("slave_connection_fsm.explicit_disconnect_handshake") {
    npr::rf::SlaveConnectionFsm fsm{};
    fsm.reset(0u);
    fsm.on_connect_ack(0x81u, 6u * kUsPerSec);
    REQUIRE(fsm.connected());

    fsm.request_disconnect(10u * kUsPerSec);
    REQUIRE(fsm.disconnecting());
    REQUIRE_FALSE(fsm.should_send_connect_req(16u * kUsPerSec));
    REQUIRE_FALSE(fsm.should_send_disconnect_req(15u * kUsPerSec + 999'999u));
    REQUIRE(fsm.should_send_disconnect_req(16u * kUsPerSec));

    fsm.mark_disconnect_req_sent(16u * kUsPerSec);
    REQUIRE_FALSE(fsm.should_send_disconnect_req(21u * kUsPerSec + 999'999u));
    REQUIRE(fsm.should_send_disconnect_req(22u * kUsPerSec));

    fsm.on_disconnect_ack(22u * kUsPerSec);
    REQUIRE(fsm.state() == npr::rf::SlaveConnectionFsm::State::Trying);
    REQUIRE(fsm.client_id() == npr::protocol::kDiscoveryClientId);
}
