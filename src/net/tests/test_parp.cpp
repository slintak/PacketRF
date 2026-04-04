#include <array>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>
#include <algorithm>

#include <catch2/catch_test_macros.hpp>

#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "net/interface_config.hpp"
#include "net/parp/arp_reply.hpp"
#include "net/parp/config.hpp"
#include "net/parp/policy.hpp"
#include "net/parp/resolver.hpp"
#include "net/parp/runtime.hpp"
#include "net/pool/pool_manager.hpp"

namespace {

std::filesystem::path make_temp_dir() {
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("net_parp_test_" + std::to_string(nonce));
    std::filesystem::create_directories(dir);
    return dir;
}

prf::net::pool::cfg::PoolConfigSection make_static_pool(prf::config::ConfigStore& store, const std::string& name) {
    prf::net::pool::cfg::PoolConfigSection section(store.open_section(prf::net::pool::cfg::make_pool_section_schema(name)));
    CHECK(section.valid());
    CHECK(section.set<prf::net::pool::cfg::PoolEnabled>(true));
    CHECK(section.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    CHECK(section.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    CHECK(section.set<prf::net::pool::cfg::PoolIpStart>(0xC0A80020u));
    CHECK(section.set<prf::net::pool::cfg::PoolIpSize>(33u));
    CHECK(section.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));
    return section;
}

std::array<uint8_t, 42> make_arp_request_frame(const uint32_t sender_ip, const uint32_t target_ip) {
    std::array<uint8_t, 42> frame{};
    frame[0] = 0xFF; frame[1] = 0xFF; frame[2] = 0xFF; frame[3] = 0xFF; frame[4] = 0xFF; frame[5] = 0xFF;
    frame[6] = 0x02; frame[7] = 0x11; frame[8] = 0x22; frame[9] = 0x33; frame[10] = 0x44; frame[11] = 0x55;
    frame[12] = 0x08; frame[13] = 0x06;
    frame[14] = 0x00; frame[15] = 0x01;
    frame[16] = 0x08; frame[17] = 0x00;
    frame[18] = 0x06;
    frame[19] = 0x04;
    frame[20] = 0x00; frame[21] = 0x01;
    frame[22] = 0x02; frame[23] = 0x11; frame[24] = 0x22; frame[25] = 0x33; frame[26] = 0x44; frame[27] = 0x55;
    frame[28] = static_cast<uint8_t>((sender_ip >> 24) & 0xFFu);
    frame[29] = static_cast<uint8_t>((sender_ip >> 16) & 0xFFu);
    frame[30] = static_cast<uint8_t>((sender_ip >> 8) & 0xFFu);
    frame[31] = static_cast<uint8_t>(sender_ip & 0xFFu);
    frame[38] = static_cast<uint8_t>((target_ip >> 24) & 0xFFu);
    frame[39] = static_cast<uint8_t>((target_ip >> 16) & 0xFFu);
    frame[40] = static_cast<uint8_t>((target_ip >> 8) & 0xFFu);
    frame[41] = static_cast<uint8_t>(target_ip & 0xFFu);
    return frame;
}

class FakeStatsSource final : public prf::net::eth::IEthNetifStatsSource {
public:
    bool status_snapshot(prf::net::eth::EthNetifStatusSnapshot* const out) const override {
        if (out == nullptr) {
            return false;
        }
        *out = snapshot_;
        return true;
    }

    prf::net::eth::EthNetifStatusSnapshot snapshot_{};
};

struct TxCapture final {
    bool ok = true;
    std::array<uint8_t, 64> frame{};
    size_t frame_size = 0u;
};

bool capture_tx(void* const ctx, const uint8_t* const frame, const size_t frame_size) {
    auto* const capture = static_cast<TxCapture*>(ctx);
    if (capture == nullptr || frame == nullptr || frame_size > capture->frame.size()) {
        return false;
    }
    if (!capture->ok) {
        return false;
    }
    capture->frame_size = frame_size;
    std::copy(frame, frame + frame_size, capture->frame.begin());
    return true;
}

}  // namespace

TEST_CASE("parp.config_parser_reads_eth_and_usb_keys") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    prf::net::cfg::EthConfigSection eth(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    prf::net::cfg::UsbConfigSection usb(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    REQUIRE(eth.valid());
    REQUIRE(usb.valid());

    REQUIRE(eth.set<prf::net::cfg::EthParpMode>("proxy"));
    REQUIRE(eth.set<prf::net::cfg::EthParpPool>("pool1"));
    REQUIRE(eth.set<prf::net::cfg::EthParpMatch>("out-of-range"));
    REQUIRE(eth.set<prf::net::cfg::EthParpTargetInterface>("np2"));
    const auto eth_cfg = prf::net::parp::parse_parp_config(eth);
    REQUIRE(eth_cfg.has_value());
    CHECK(eth_cfg->mode == prf::net::parp::ParpMode::Proxy);
    CHECK(eth_cfg->match == prf::net::parp::ParpMatch::OutOfRange);

    const auto usb_cfg = prf::net::parp::parse_parp_config(usb);
    REQUIRE(usb_cfg.has_value());
    CHECK(usb_cfg->mode == prf::net::parp::ParpMode::Standard);

    std::filesystem::remove_all(root);
}

TEST_CASE("parp.arp_reply_builder_builds_reply_from_request") {
    const auto request_frame = make_arp_request_frame(0xC0A80032u, 0xC0A80020u);
    prf::net::eth::ArpFrameEvent event{};
    REQUIRE(prf::net::eth::parse_arp_frame_event(request_frame.data(), request_frame.size(), true, &event));
    std::array<uint8_t, 6> ingress_mac{{0x02, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE}};
    std::array<uint8_t, prf::net::parp::kArpEthernetIpv4FrameBytes> reply{};
    REQUIRE(prf::net::parp::build_arp_reply_frame(event, ingress_mac, &reply));
    CHECK(reply[12] == 0x08u);
    CHECK(reply[13] == 0x06u);
    CHECK(reply[20] == 0x00u);
    CHECK(reply[21] == 0x02u);
    CHECK(reply[6] == ingress_mac[0]);
    CHECK(reply[11] == ingress_mac[5]);
}

TEST_CASE("parp.policy_guardrails_reject_non_unicast_and_subnet_boundaries") {
    prf::net::pool::PoolSnapshot snapshot{};
    snapshot.valid = true;
    snapshot.ip_start = 0xC0A80020u;
    snapshot.ip_size = 33u;
    snapshot.subnet_mask = 0xFFFFFF00u;
    CHECK_FALSE(prf::net::parp::parp_target_ip_guardrail_ok(0u, 0u, snapshot));
    CHECK_FALSE(prf::net::parp::parp_target_ip_guardrail_ok(0xFFFFFFFFu, 0u, snapshot));
    CHECK_FALSE(prf::net::parp::parp_target_ip_guardrail_ok(0xE0000001u, 0u, snapshot));
    CHECK_FALSE(prf::net::parp::parp_target_ip_guardrail_ok(0xC0A80000u, 0u, snapshot));
    CHECK_FALSE(prf::net::parp::parp_target_ip_guardrail_ok(0xC0A800FFu, 0u, snapshot));
    CHECK(prf::net::parp::parp_target_ip_guardrail_ok(0xC0A80040u, 0xC0A80002u, snapshot));
}

TEST_CASE("parp.runtime_consumes_matching_requests_and_exposes_status") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<prf::config::UnixFileConfigBackend>(root);
    prf::config::ConfigStore store(backend);

    auto pool = make_static_pool(store, "pool1");
    prf::net::cfg::EthConfigSection eth(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(eth.valid());
    REQUIRE(eth.set<prf::net::cfg::EthParpMode>("proxy"));
    REQUIRE(eth.set<prf::net::cfg::EthParpPool>("pool1"));
    REQUIRE(eth.set<prf::net::cfg::EthParpMatch>("in-range"));
    REQUIRE(eth.set<prf::net::cfg::EthParpTargetInterface>("np2"));

    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> sections{{&pool}};
    prf::net::pool::Ipv4PoolManager pool_manager{};
    REQUIRE(pool_manager.init(sections));

    FakeStatsSource stats{};
    stats.snapshot_.ip = 0xC0A80002u;
    prf::net::parp::InterfaceParpRuntime runtime{};
    const std::array<const char*, 3> known_ifaces{{"np2", "et1", "us0"}};
    REQUIRE(runtime.bind_eth_config(
        "et1",
        &eth,
        &pool_manager,
        &stats,
        std::span<const char* const>(known_ifaces.data(), known_ifaces.size())
    ));

    const auto frame = make_arp_request_frame(0xC0A80032u, 0xC0A80021u);
    prf::net::eth::ArpFrameEvent event{};
    REQUIRE(prf::net::eth::parse_arp_frame_event(frame.data(), frame.size(), true, &event));

    TxCapture capture{};
    std::array<uint8_t, 6> ingress_mac{{0x02, 0x10, 0x20, 0x30, 0x40, 0x50}};
    prf::net::eth::ArpIngressContext ctx{};
    ctx.iface_name = "et1";
    ctx.ingress_mac = ingress_mac.data();
    ctx.frame = frame.data();
    ctx.frame_size = frame.size();
    ctx.event = event;
    ctx.emit_tx_frame = &capture_tx;
    ctx.emit_tx_frame_user_ctx = &capture;

    CHECK(runtime.on_arp_request(ctx) == prf::net::eth::ArpIngressHandlerResult::Consumed);
    CHECK(capture.frame_size == prf::net::parp::kArpEthernetIpv4FrameBytes);

    prf::net::parp::ParpStatusSnapshot status{};
    REQUIRE(runtime.status_snapshot(&status));
    CHECK(status.enabled);
    CHECK(status.valid);
    CHECK(status.requests_seen == 1u);
    CHECK(status.replies_sent == 1u);
    CHECK(status.match_hits == 1u);

    std::filesystem::remove_all(root);
}

TEST_CASE("parp.route_resolver_applies_r1_r2_r3_and_table_cases") {
    prf::net::parp::ParpRouteRule rule{};
    REQUIRE(prf::net::parp::encode_netif_name("et1", &rule.ingress_interface));
    REQUIRE(prf::net::parp::encode_netif_name("np2", &rule.target_interface));
    rule.mode = prf::net::parp::ParpMode::Proxy;
    rule.match = prf::net::parp::ParpMatch::OutOfRange;
    rule.enabled = true;
    rule.valid = true;
    rule.pool_snapshot.valid = true;
    rule.pool_snapshot.ip_start = 0xC0A80020u;  // 192.168.0.32
    rule.pool_snapshot.ip_size = 33u;            // .32 .. .64
    rule.pool_snapshot.subnet_mask = 0xFFFFFF00u;
    std::array<prf::net::parp::ParpRouteRule, 1> rules{{rule}};

    struct Case final {
        uint32_t src;
        uint32_t dst;
        bool matched;
        prf::net::parp::ParpResolvedRule expected_rule;
        const char* out;
    };

    const std::array<Case, 15> cases{{
        {0xC0A80001u, 0xC0A80021u, true, prf::net::parp::ParpResolvedRule::R1, "et1"},       // 0.1 -> 0.33
        {0xC0A82A02u, 0xC0A80021u, true, prf::net::parp::ParpResolvedRule::R1, "et1"},       // 42.2 -> 0.33
        {0xC0A82A02u, 0xC0A80020u, true, prf::net::parp::ParpResolvedRule::R1, "et1"},       // 42.2 -> 0.32
        {0xC0A8C805u, 0xC0A80021u, true, prf::net::parp::ParpResolvedRule::R1, "et1"},       // 200.5 -> 0.33
        {0xC0A80021u, 0xC0A80001u, true, prf::net::parp::ParpResolvedRule::R2, "np2"},       // 0.33 -> 0.1
        {0xC0A80021u, 0xC0A80002u, true, prf::net::parp::ParpResolvedRule::R2, "np2"},       // 0.33 -> 0.2
        {0xC0A80021u, 0xC0A80041u, true, prf::net::parp::ParpResolvedRule::R2, "np2"},       // 0.33 -> 0.65
        {0xC0A82A02u, 0xC0A80001u, true, prf::net::parp::ParpResolvedRule::R3, "np2"},       // 42.2 -> 0.1
        {0xC0A82A02u, 0xC0A80002u, true, prf::net::parp::ParpResolvedRule::R3, "np2"},       // 42.2 -> 0.2
        {0xC0A8C805u, 0xC0A80001u, true, prf::net::parp::ParpResolvedRule::R3, "np2"},       // 200.5 -> 0.1
        {0xC0A80021u, 0xC0A80022u, true, prf::net::parp::ParpResolvedRule::R1, "et1"},       // 0.33 -> 0.34
        {0xC0A80021u, 0xC0A80020u, true, prf::net::parp::ParpResolvedRule::R1, "et1"},       // 0.33 -> 0.32
        {0xC0A80021u, 0xC0A82A02u, false, prf::net::parp::ParpResolvedRule::None, ""},       // 0.33 -> 42.2
        {0xC0A80021u, 0x08080808u, false, prf::net::parp::ParpResolvedRule::None, ""},       // 0.33 -> 8.8.8.8
        {0xC0A82A02u, 0xC0A82A01u, false, prf::net::parp::ParpResolvedRule::None, ""},       // 42.2 -> 42.1
    }};

    for (const auto& tc : cases) {
        const auto decision = prf::net::parp::resolve_parp_route(rules, tc.src, tc.dst);
        CHECK(decision.matched == tc.matched);
        CHECK(decision.rule == tc.expected_rule);
        if (tc.matched) {
            const auto& matched_rule = rules[decision.matched_rule_index];
            const std::string_view out_name =
                (decision.rule == prf::net::parp::ParpResolvedRule::R1)
                    ? prf::net::parp::decode_netif_name(matched_rule.ingress_interface)
                    : prf::net::parp::decode_netif_name(matched_rule.target_interface);
            CHECK(out_name == tc.out);
        } else {
            CHECK(decision.matched_rule_index == 0u);
        }
    }
}

TEST_CASE("parp.route_resolver_reports_conflict_for_different_outputs") {
    prf::net::parp::ParpRouteRule a{};
    REQUIRE(prf::net::parp::encode_netif_name("et1", &a.ingress_interface));
    REQUIRE(prf::net::parp::encode_netif_name("np2", &a.target_interface));
    a.mode = prf::net::parp::ParpMode::Proxy;
    a.match = prf::net::parp::ParpMatch::OutOfRange;
    a.enabled = true;
    a.valid = true;
    a.pool_snapshot.valid = true;
    a.pool_snapshot.ip_start = 0xC0A80020u;
    a.pool_snapshot.ip_size = 33u;
    a.pool_snapshot.subnet_mask = 0xFFFFFF00u;

    prf::net::parp::ParpRouteRule b = a;
    REQUIRE(prf::net::parp::encode_netif_name("ppp1", &b.target_interface));

    const std::array<prf::net::parp::ParpRouteRule, 2> rules{{a, b}};
    const auto decision = prf::net::parp::resolve_parp_route(rules, 0xC0A80021u, 0xC0A80001u);
    CHECK_FALSE(decision.matched);
    CHECK(decision.rule == prf::net::parp::ParpResolvedRule::Conflict);
}

TEST_CASE("parp.route_resolver_drops_broadcast_multicast_and_loopback") {
    prf::net::parp::ParpRouteRule rule{};
    REQUIRE(prf::net::parp::encode_netif_name("et1", &rule.ingress_interface));
    REQUIRE(prf::net::parp::encode_netif_name("np2", &rule.target_interface));
    rule.mode = prf::net::parp::ParpMode::Proxy;
    rule.match = prf::net::parp::ParpMatch::OutOfRange;
    rule.enabled = true;
    rule.valid = true;
    rule.pool_snapshot.valid = true;
    rule.pool_snapshot.ip_start = 0xC0A80020u;
    rule.pool_snapshot.ip_size = 33u;
    rule.pool_snapshot.subnet_mask = 0xFFFFFF00u;
    const std::array<prf::net::parp::ParpRouteRule, 1> rules{{rule}};

    CHECK_FALSE(prf::net::parp::resolve_parp_route(rules, 0xC0A80021u, 0xFFFFFFFFu).matched);
    CHECK_FALSE(prf::net::parp::resolve_parp_route(rules, 0xC0A80021u, 0xE0000001u).matched);
    CHECK_FALSE(prf::net::parp::resolve_parp_route(rules, 0x7F000001u, 0xC0A80001u).matched);
}

TEST_CASE("parp.route_resolver_ignores_non_v1_rules") {
    prf::net::parp::ParpRouteRule in_range{};
    REQUIRE(prf::net::parp::encode_netif_name("et1", &in_range.ingress_interface));
    REQUIRE(prf::net::parp::encode_netif_name("np2", &in_range.target_interface));
    in_range.mode = prf::net::parp::ParpMode::Proxy;
    in_range.match = prf::net::parp::ParpMatch::InRange;
    in_range.enabled = true;
    in_range.valid = true;
    in_range.pool_snapshot.valid = true;
    in_range.pool_snapshot.ip_start = 0xC0A80020u;
    in_range.pool_snapshot.ip_size = 33u;
    in_range.pool_snapshot.subnet_mask = 0xFFFFFF00u;

    prf::net::parp::ParpRouteRule standard = in_range;
    standard.mode = prf::net::parp::ParpMode::Standard;
    standard.match = prf::net::parp::ParpMatch::OutOfRange;

    const std::array<prf::net::parp::ParpRouteRule, 2> rules{{in_range, standard}};
    CHECK_FALSE(prf::net::parp::resolve_parp_route(rules, 0xC0A80021u, 0xC0A80001u).matched);
}
