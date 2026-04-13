#include <array>
#include <chrono>
#include <filesystem>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "net/pool/pool_manager.hpp"
#include "npr/common/frame_codec.hpp"
#include "npr/frames/signaling_frame.hpp"
#include "npr/mac/mac_engine_factory.hpp"
#include "npr/phy/radio_profile_registry.hpp"
#include "npr/protocol.hpp"

namespace {

uint32_t read_u32_be(const uint8_t* const data) {
    return
        (static_cast<uint32_t>(data[0]) << 24u) |
        (static_cast<uint32_t>(data[1]) << 16u) |
        (static_cast<uint32_t>(data[2]) << 8u) |
        static_cast<uint32_t>(data[3]);
}

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("npr_mac_factory_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

prf::net::pool::cfg::PoolConfigSection make_static_pool(
    prf::config::ConfigStore& store,
    const std::string& name
) {
    prf::net::pool::cfg::PoolConfigSection section(store.open_section(prf::net::pool::cfg::make_pool_section_schema(name)));
    CHECK(section.valid());
    CHECK(section.set<prf::net::pool::cfg::PoolEnabled>(true));
    CHECK(section.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    CHECK(section.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    CHECK(section.set<prf::net::pool::cfg::PoolIpStart>(0xC0A80110u));
    CHECK(section.set<prf::net::pool::cfg::PoolIpSize>(8u));
    CHECK(section.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));
    CHECK(section.set<prf::net::pool::cfg::PoolGatewayActive>(true));
    CHECK(section.set<prf::net::pool::cfg::PoolGateway>(0xC0A80101u));
    CHECK(section.set<prf::net::pool::cfg::PoolDnsActive>(false));
    CHECK(section.set<prf::net::pool::cfg::PoolDnsServer>(0u));
    return section;
}

bool decode_frame(
    const npr::rf::NprFrameCodec& codec,
    const uint8_t* frame,
    const size_t frame_size,
    uint8_t* decoded,
    const size_t decoded_capacity,
    size_t* out_decoded_size
) {
    if (out_decoded_size != nullptr) {
        *out_decoded_size = 0u;
    }
    if (frame == nullptr || frame_size < 2u || decoded == nullptr || out_decoded_size == nullptr) {
        return false;
    }
    const auto res = codec.decode(frame + 1u, frame_size - 1u, decoded, decoded_capacity);
    if (!res.ok) {
        return false;
    }
    *out_decoded_size = res.decoded_size;
    return true;
}

}  // namespace

TEST_CASE("mac_engine_factory.builds_initialized_slave_engine_from_npr_config") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    REQUIRE(config.valid());
    REQUIRE(config.set<npr::cfg::Role>("slave"));
    REQUIRE(config.set<npr::cfg::Callsign>("OK5VAS-RP"));
    REQUIRE(config.set<npr::cfg::SlaveRequestedIpSize>(1u));
    REQUIRE(config.commit());

    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec(&diagnostics);
    const npr::rf::RadioProfile* profile = npr::rf::RadioProfileRegistry::find(24u);
    REQUIRE(profile != nullptr);

    const npr::rf::MacEngineCommonInit common_init{
        profile,
        &diagnostics,
        &codec,
        {0x11u, 0x22u},
        "OK5VAS-RP",
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u,
    };
    auto mac_engine = npr::rf::create_mac_engine(config, common_init);
    REQUIRE(mac_engine != nullptr);
    CHECK_FALSE(mac_engine->connected());

    npr::rf::MacUnslottedTxPlan tx_plan{};
    REQUIRE(mac_engine->plan_unslotted_tx(1234u, npr::rf::MacUnslottedAction::ConnectReq, &tx_plan));
    REQUIRE(tx_plan.kind == npr::rf::SlotTxFrameKind::ConnectReq);
    REQUIRE(tx_plan.frame_size > 0u);

    std::array<uint8_t, 384u> decoded{};
    size_t decoded_size = 0u;
    REQUIRE(decode_frame(codec, tx_plan.frame.data(), tx_plan.frame_size, decoded.data(), decoded.size(), &decoded_size));
    REQUIRE(decoded_size >= 27u);
    REQUIRE(decoded[1u] == npr::protocol::proto_id::kSignaling);
    REQUIRE(decoded[2u] == npr::protocol::signaling_type::kConnectReq);
    CHECK(read_u32_be(decoded.data() + 20u) == 2u);

    std::filesystem::remove_all(root);
}

TEST_CASE("mac_engine_factory.builds_initialized_master_engine_from_npr_config") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    auto pool3 = make_static_pool(store, "pool3");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool3}};
    prf::net::pool::Ipv4PoolManager pool_manager;
    REQUIRE(pool_manager.init(pools));
    REQUIRE(config.valid());
    REQUIRE(config.set<npr::cfg::Role>("master"));
    REQUIRE(config.set<npr::cfg::Callsign>("OK5VAS-RP"));
    REQUIRE(config.set<npr::cfg::MasterPool>("pool3"));
    REQUIRE(config.commit());

    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec(&diagnostics);
    const npr::rf::RadioProfile* profile = npr::rf::RadioProfileRegistry::find(24u);
    REQUIRE(profile != nullptr);

    const npr::rf::MacEngineCommonInit common_init{
        profile,
        &diagnostics,
        &codec,
        {0x11u, 0x22u},
        "OK5VAS-RP",
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u,
        &pool_manager,
        "pool3",
    };
    auto mac_engine = npr::rf::create_mac_engine(config, common_init);
    REQUIRE(mac_engine != nullptr);
    CHECK(mac_engine->connected());
    CHECK(mac_engine->client_id() == npr::protocol::kBroadcastClientId);
    CHECK(mac_engine->slot_budget_us() >= profile->reduced_microslot_duration_us);
    CHECK(mac_engine->slot_budget_us() <= profile->tdma_frame_duration_us);

    std::filesystem::remove_all(root);
}

TEST_CASE("mac_engine_factory.rebuilds_different_role_after_config_role_change") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    auto pool3 = make_static_pool(store, "pool3");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool3}};
    prf::net::pool::Ipv4PoolManager pool_manager;
    REQUIRE(pool_manager.init(pools));
    REQUIRE(config.valid());
    REQUIRE(config.set<npr::cfg::Callsign>("OK5VAS-RP"));
    REQUIRE(config.set<npr::cfg::SlaveRequestedIpSize>(2u));
    REQUIRE(config.set<npr::cfg::MasterPool>("pool3"));

    npr::rf::NprDiagnostics diagnostics{};
    npr::rf::NprFrameCodec codec(&diagnostics);
    const npr::rf::RadioProfile* profile = npr::rf::RadioProfileRegistry::find(24u);
    REQUIRE(profile != nullptr);

    const npr::rf::MacEngineCommonInit common_init{
        profile,
        &diagnostics,
        &codec,
        {0x11u, 0x22u},
        "OK5VAS-RP",
        2'000'000ull,
        5'000'000ull,
        500'000ull,
        2u,
        &pool_manager,
        "pool3",
    };

    REQUIRE(config.set<npr::cfg::Role>("slave"));
    REQUIRE(config.commit());
    auto slave_engine = npr::rf::create_mac_engine(config, common_init);
    REQUIRE(slave_engine != nullptr);
    CHECK_FALSE(slave_engine->connected());
    CHECK(slave_engine->client_id() == npr::protocol::kDiscoveryClientId);

    REQUIRE(config.set<npr::cfg::Role>("master"));
    REQUIRE(config.commit());
    auto master_engine = npr::rf::create_mac_engine(config, common_init);
    REQUIRE(master_engine != nullptr);
    CHECK(master_engine->connected());
    CHECK(master_engine->client_id() == npr::protocol::kBroadcastClientId);

    std::filesystem::remove_all(root);
}
