#include <catch2/catch_test_macros.hpp>

#include "npr/runtime/pool_source_sync.hpp"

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

}  // namespace

TEST_CASE("pool_source_sync.clears_published_source_when_phy_becomes_not_ready") {
    FakePoolSourceSink sink{};
    npr::rf::detail::PoolSourcePublishState state{};
    npr::rf::NprNetworkConfig cfg{};
    cfg.valid = true;
    cfg.revision = 7u;
    cfg.ip_start = 0x0A0A0001u;
    cfg.ip_size = 8u;
    cfg.modem_ip = 0x0A0A0002u;
    cfg.subnet_mask = 0xFFFFFF00u;

    npr::rf::detail::sync_pool_source_snapshot(&sink, true, true, cfg, &state);
    REQUIRE(sink.publish_calls == 1u);
    REQUIRE(state.published);
    REQUIRE(state.revision == 7u);
    CHECK(sink.last_snapshot.valid);
    CHECK(sink.last_snapshot.ip_start == 0x0A0A0001u);
    CHECK(sink.last_snapshot.ip_size == 8u);
    CHECK(sink.last_snapshot.interface_ip_valid);
    CHECK(sink.last_snapshot.interface_ip == 0x0A0A0002u);

    npr::rf::detail::sync_pool_source_snapshot(&sink, false, true, cfg, &state);
    CHECK(sink.clear_calls == 1u);
    CHECK(sink.last_clear_source == "np2");
    CHECK_FALSE(state.published);
    CHECK(state.revision == 0u);
}

TEST_CASE("pool_source_sync.single_ip_assignment_publishes_full_pool_range") {
    FakePoolSourceSink sink{};
    npr::rf::detail::PoolSourcePublishState state{};
    npr::rf::NprNetworkConfig cfg{};
    cfg.valid = true;
    cfg.revision = 3u;
    cfg.ip_start = 0x0A0A0001u;
    cfg.ip_size = 1u;
    cfg.modem_ip = 0x0A0A0002u;
    cfg.subnet_mask = 0xFFFFFF00u;

    npr::rf::detail::sync_pool_source_snapshot(&sink, true, true, cfg, &state);
    REQUIRE(sink.publish_calls == 1u);
    CHECK(sink.last_snapshot.valid);
    CHECK(sink.last_snapshot.ip_start == 0x0A0A0001u);
    CHECK(sink.last_snapshot.ip_size == 1u);
}
