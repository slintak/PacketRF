#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "system/task_health.hpp"

namespace {

using prf::system::TaskHealthMonitor;
using prf::system::TaskHealthTaskId;

}  // namespace

TEST_CASE("task_health.required_tasks_must_publish_fresh_heartbeat") {
    TaskHealthMonitor monitor{2500u};
    monitor.set_required(TaskHealthTaskId::System, true, 0u);
    monitor.set_required(TaskHealthTaskId::Network, true, 0u);
    monitor.publish_heartbeat(TaskHealthTaskId::System, 100u);

    const auto snapshot = monitor.snapshot(2601u);

    REQUIRE_FALSE(snapshot.all_required_healthy);
    REQUIRE(snapshot.has_first_unhealthy_task);
    CHECK(snapshot.first_unhealthy_task == TaskHealthTaskId::System);
    CHECK(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::System)].healthy == false);
    CHECK(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::Network)].healthy == false);
    CHECK(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::Network)].observed == false);
}

TEST_CASE("task_health_required_task_gets_startup_grace_after_registration") {
    TaskHealthMonitor monitor{2500u};
    monitor.set_required(TaskHealthTaskId::System, true, 100u);

    const auto snapshot = monitor.snapshot(2400u);

    REQUIRE(snapshot.all_required_healthy);
    CHECK_FALSE(snapshot.has_first_unhealthy_task);
    CHECK(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::System)].required);
    CHECK_FALSE(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::System)].observed);
    CHECK(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::System)].healthy);
    CHECK(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::System)].age_ms == 2300u);
}

TEST_CASE("task_health_startup_grace_expires_without_first_heartbeat") {
    TaskHealthMonitor monitor{2500u};
    monitor.set_required(TaskHealthTaskId::Network, true, 100u);

    const auto snapshot = monitor.snapshot(2601u);

    REQUIRE_FALSE(snapshot.all_required_healthy);
    REQUIRE(snapshot.has_first_unhealthy_task);
    CHECK(snapshot.first_unhealthy_task == TaskHealthTaskId::Network);
    CHECK(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::Network)].age_ms == 2501u);
    CHECK_FALSE(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::Network)].observed);
    CHECK_FALSE(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::Network)].healthy);
}

TEST_CASE("task_health.optional_task_does_not_block_watchdog") {
    TaskHealthMonitor monitor{2500u};
    monitor.set_required(TaskHealthTaskId::System, true, 0u);
    monitor.set_required(TaskHealthTaskId::Pppos, false, 0u);
    monitor.publish_heartbeat(TaskHealthTaskId::System, 100u);

    const auto snapshot = monitor.snapshot(2000u);

    REQUIRE(snapshot.all_required_healthy);
    CHECK_FALSE(snapshot.has_first_unhealthy_task);
    CHECK(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::Pppos)].healthy);
    CHECK_FALSE(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::Pppos)].observed);
}

TEST_CASE("task_health.first_unhealthy_task_follows_enum_order") {
    TaskHealthMonitor monitor{2500u};
    monitor.set_required(TaskHealthTaskId::System, true, 0u);
    monitor.set_required(TaskHealthTaskId::Network, true, 0u);
    monitor.set_required(TaskHealthTaskId::Coap, true, 0u);
    monitor.publish_heartbeat(TaskHealthTaskId::Coap, 100u);

    const auto snapshot = monitor.snapshot(2601u);

    REQUIRE_FALSE(snapshot.all_required_healthy);
    REQUIRE(snapshot.has_first_unhealthy_task);
    CHECK(snapshot.first_unhealthy_task == TaskHealthTaskId::System);
}

TEST_CASE("task_health_freshness_transitions_to_stale_after_timeout") {
    TaskHealthMonitor monitor{2500u};
    monitor.set_required(TaskHealthTaskId::Radio1, true, 0u);
    monitor.publish_heartbeat(TaskHealthTaskId::Radio1, 100u);

    const auto fresh = monitor.snapshot(2400u);
    const auto stale = monitor.snapshot(2601u);

    REQUIRE(fresh.all_required_healthy);
    CHECK(fresh.tasks[static_cast<size_t>(TaskHealthTaskId::Radio1)].age_ms == 2300u);
    REQUIRE_FALSE(stale.all_required_healthy);
    CHECK(stale.tasks[static_cast<size_t>(TaskHealthTaskId::Radio1)].age_ms == 2501u);
    CHECK_FALSE(stale.tasks[static_cast<size_t>(TaskHealthTaskId::Radio1)].healthy);
}

TEST_CASE("task_health_first_heartbeat_before_grace_timeout_keeps_task_healthy") {
    TaskHealthMonitor monitor{2500u};
    monitor.set_required(TaskHealthTaskId::Coap, true, 100u);
    monitor.publish_heartbeat(TaskHealthTaskId::Coap, 2400u);

    const auto snapshot = monitor.snapshot(2601u);

    REQUIRE(snapshot.all_required_healthy);
    CHECK(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::Coap)].observed);
    CHECK(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::Coap)].age_ms == 201u);
    CHECK(snapshot.tasks[static_cast<size_t>(TaskHealthTaskId::Coap)].healthy);
}

TEST_CASE("task_health_late_first_heartbeat_recovers_stale_task") {
    TaskHealthMonitor monitor{2500u};
    monitor.set_required(TaskHealthTaskId::Radio1, true, 100u);

    const auto stale = monitor.snapshot(2601u);
    monitor.publish_heartbeat(TaskHealthTaskId::Radio1, 3000u);
    const auto recovered = monitor.snapshot(3200u);

    REQUIRE_FALSE(stale.all_required_healthy);
    REQUIRE(recovered.all_required_healthy);
    CHECK(recovered.tasks[static_cast<size_t>(TaskHealthTaskId::Radio1)].observed);
    CHECK(recovered.tasks[static_cast<size_t>(TaskHealthTaskId::Radio1)].age_ms == 200u);
}

TEST_CASE("task_health_reenabling_required_task_restarts_startup_grace") {
    TaskHealthMonitor monitor{2500u};
    monitor.set_required(TaskHealthTaskId::Pppos, true, 100u);

    const auto first_stale = monitor.snapshot(2601u);
    monitor.set_required(TaskHealthTaskId::Pppos, false, 2700u);
    monitor.set_required(TaskHealthTaskId::Pppos, true, 5000u);
    const auto second_grace = monitor.snapshot(7000u);

    REQUIRE_FALSE(first_stale.all_required_healthy);
    REQUIRE(second_grace.all_required_healthy);
    CHECK_FALSE(second_grace.tasks[static_cast<size_t>(TaskHealthTaskId::Pppos)].observed);
    CHECK(second_grace.tasks[static_cast<size_t>(TaskHealthTaskId::Pppos)].age_ms == 2000u);
}

TEST_CASE("task_health_watchdog_marker_roundtrip") {
    const uint32_t marker = TaskHealthMonitor::encode_watchdog_marker(TaskHealthTaskId::Radio1);
    TaskHealthTaskId decoded = TaskHealthTaskId::System;

    REQUIRE(TaskHealthMonitor::decode_watchdog_marker(marker, &decoded));
    CHECK(decoded == TaskHealthTaskId::Radio1);
    CHECK_FALSE(TaskHealthMonitor::decode_watchdog_marker(0u, nullptr));
}
