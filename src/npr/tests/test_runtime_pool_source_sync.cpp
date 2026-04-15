#include <catch2/catch_test_macros.hpp>

#include "npr/runtime/runtime_pool_source_sync.hpp"

namespace {

class FakePoolSourceSink final : public prf::net::pool::IPoolSourceSink {
public:
    bool publish_source_snapshot(std::string_view source_interface, const prf::net::pool::PoolSourceSnapshot& snapshot) override {
        last_source = source_interface;
        last_snapshot = snapshot;
        ++publish_calls;
        return true;
    }

    bool clear_source_snapshot(std::string_view source_interface) override {
        last_clear_source = source_interface;
        ++clear_calls;
        return true;
    }

    std::string last_source{};
    std::string last_clear_source{};
    prf::net::pool::PoolSourceSnapshot last_snapshot{};
    size_t publish_calls = 0u;
    size_t clear_calls = 0u;
};

class FakeMacEngine final : public npr::rf::IMacEngine {
public:
    bool init(const npr::rf::MacInitParams& /*params*/) override { return true; }
    void reset(uint64_t /*now_us*/) override {}
    bool process_received_packet(
        const uint8_t* /*packet*/,
        size_t /*packet_size*/,
        uint64_t /*packet_time_us*/,
        bool /*local_rssi_valid*/,
        uint8_t /*local_rssi*/,
        npr::rf::MacRxProcessResult* /*out*/
    ) override {
        return false;
    }
    void tick(const npr::rf::MacTickInput& /*input*/, npr::rf::MacTickPlan* /*out_plan*/) override {}
    bool plan_unslotted_tx(
        uint64_t /*now_us*/,
        npr::rf::MacUnslottedAction /*action*/,
        npr::rf::MacUnslottedTxPlan* /*out*/
    ) override {
        return false;
    }
    void on_unslotted_tx_result(npr::rf::MacUnslottedAction /*action*/, bool /*sent*/, uint64_t /*now_us*/) override {}
    uint32_t slot_budget_us() const override { return 0u; }
    bool should_continue_slot_burst(uint32_t /*sent_in_slot*/, uint64_t /*now_us*/, const npr::rf::SlotTxTimeBudget& /*slot_budget*/) const override {
        return false;
    }
    bool plan_slot_burst_tx(const npr::rf::MacSlotBurstPlanInput& /*in*/, npr::rf::MacSlotBurstPlanResult* /*out*/) override {
        return false;
    }
    npr::rf::MacSlotBurstPlanAction on_slot_burst_plan_result(const npr::rf::MacSlotBurstPlanResult& /*plan*/) override {
        return npr::rf::MacSlotBurstPlanAction::Stop;
    }
    bool on_slot_burst_tx_result(const npr::rf::MacSlotBurstTxFeedback& /*feedback*/) override { return false; }
    void on_tx_success(npr::rf::SlotTxFrameKind /*kind*/, uint64_t /*now_us*/) override {}
    void on_tx_failure() override {}
    bool enqueue_ipv4_uplink_packet(const uint8_t* /*packet*/, size_t /*packet_size*/) override { return false; }
    bool peek_ipv4_downlink_packet(uint8_t* /*out*/, size_t /*out_capacity*/, size_t* /*out_size*/) const override { return false; }
    bool consume_ipv4_downlink_packet() override { return false; }
    bool network_config_snapshot(npr::rf::NprNetworkConfig* out) const override {
        ++snapshot_calls;
        if (!snapshot_valid || out == nullptr) {
            return false;
        }
        *out = network_config;
        return true;
    }
    size_t who_cache_snapshot(npr::rf::SignalingWhoEntry* /*out_entries*/, size_t /*max_entries*/) const override { return 0u; }
    bool connected() const override { return false; }
    uint8_t client_id() const override { return 0u; }
    uint64_t sync_age_us(uint64_t /*now_us*/) const override { return 0u; }
    uint64_t allocation_age_us(uint64_t /*now_us*/) const override { return 0u; }
    void log_signaling_stats_periodic(uint64_t /*now_us*/) override {}

    mutable size_t snapshot_calls = 0u;
    bool snapshot_valid = true;
    npr::rf::NprNetworkConfig network_config{};
};

}  // namespace

TEST_CASE("runtime_pool_source_sync.clears_published_source_when_phy_is_not_ready") {
    FakePoolSourceSink sink{};
    FakeMacEngine mac{};
    npr::rf::detail::PoolSourcePublishState state{};

    mac.network_config.valid = true;
    mac.network_config.revision = 7u;
    mac.network_config.ip_start = 0x0A0A0001u;
    mac.network_config.ip_size = 8u;
    mac.network_config.modem_ip = 0x0A0A0002u;
    mac.network_config.subnet_mask = 0xFFFFFF00u;

    npr::rf::detail::sync_pool_source_snapshot_from_runtime(&sink, true, &mac, &state);
    REQUIRE(sink.publish_calls == 1u);
    REQUIRE(mac.snapshot_calls == 1u);
    REQUIRE(state.published);
    CHECK(sink.last_snapshot.valid);
    CHECK(sink.last_snapshot.ip_start == 0x0A0A0001u);
    CHECK(sink.last_snapshot.ip_size == 8u);
    CHECK(sink.last_snapshot.interface_ip_valid);
    CHECK(sink.last_snapshot.interface_ip == 0x0A0A0002u);

    npr::rf::detail::sync_pool_source_snapshot_from_runtime(&sink, false, &mac, &state);
    CHECK(sink.clear_calls == 1u);
    CHECK(sink.last_clear_source == "np2");
    CHECK(mac.snapshot_calls == 1u);
    CHECK_FALSE(state.published);
    CHECK(state.revision == 0u);
}

TEST_CASE("runtime_pool_source_sync.finalize_after_not_ready_clears_without_republish") {
    FakePoolSourceSink sink{};
    FakeMacEngine mac{};
    npr::rf::detail::PoolSourcePublishState state{};

    mac.network_config.valid = true;
    mac.network_config.revision = 9u;
    mac.network_config.ip_start = 0x0A0A0010u;
    mac.network_config.ip_size = 4u;
    mac.network_config.modem_ip = 0x0A0A0011u;
    mac.network_config.subnet_mask = 0xFFFFFF00u;

    REQUIRE(npr::rf::detail::finalize_pool_source_after_phy_iteration(&sink, true, &mac, &state));
    REQUIRE(sink.publish_calls == 1u);
    REQUIRE(mac.snapshot_calls == 1u);
    REQUIRE(state.published);
    CHECK(sink.last_snapshot.valid);
    CHECK(sink.last_snapshot.ip_start == 0x0A0A0010u);
    CHECK(sink.last_snapshot.ip_size == 4u);

    CHECK_FALSE(npr::rf::detail::finalize_pool_source_after_phy_iteration(&sink, false, &mac, &state));
    CHECK(sink.clear_calls == 1u);
    CHECK(sink.publish_calls == 1u);
    CHECK(mac.snapshot_calls == 1u);
    CHECK_FALSE(state.published);
    CHECK(state.revision == 0u);
}

TEST_CASE("runtime_pool_source_sync.single_ip_assignment_publishes_full_pool_source") {
    FakePoolSourceSink sink{};
    FakeMacEngine mac{};
    npr::rf::detail::PoolSourcePublishState state{};

    mac.network_config.valid = true;
    mac.network_config.revision = 5u;
    mac.network_config.ip_start = 0x0A0A0020u;
    mac.network_config.ip_size = 1u;
    mac.network_config.modem_ip = 0x0A0A0021u;
    mac.network_config.subnet_mask = 0xFFFFFF00u;

    npr::rf::detail::sync_pool_source_snapshot_from_runtime(&sink, true, &mac, &state);
    REQUIRE(sink.publish_calls == 1u);
    CHECK(sink.last_snapshot.valid);
    CHECK(sink.last_snapshot.ip_start == 0x0A0A0020u);
    CHECK(sink.last_snapshot.ip_size == 1u);
}
