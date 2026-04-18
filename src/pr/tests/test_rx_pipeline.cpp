#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "pr/rx_pipeline.hpp"
#include "pr/tests/ax25_test_utils.hpp"
#include "pr/tests/hdlc_test_utils.hpp"

TEST_CASE("RX pipeline connects AFSK to AX25 parser and reports stats", "[pr][pipeline]") {
    using prf::pr::tests::ax25_utils::AddressSpec;
    using prf::pr::tests::ax25_utils::build_ui_frame_no_fcs;
    using prf::pr::tests::ax25_utils::with_fcs;
    using prf::pr::tests::hdlc_utils::build_hdlc_frame_levels;

    prf::pr::RxPipeline pipeline;
    pipeline.reset();

    const std::vector<std::uint8_t> ip_payload = {0x45U, 0x00U, 0x00U, 0x2CU, 0x11U, 0x22U, 0x33U};
    const auto ui_frame = build_ui_frame_no_fcs(
        AddressSpec{"APRS", 0U, false},
        AddressSpec{"OK1ABC", 1U, false},
        {},
        0xCCU,
        ip_payload);
    const auto levels = build_hdlc_frame_levels(with_fcs(ui_frame));
    for (const bool level : levels) {
        pipeline.process_level_bit(level);
    }

    prf::pr::ax25::ParsedUiFrame parsed{};
    REQUIRE(pipeline.pop_ui_frame(&parsed));
    REQUIRE(parsed.pid == 0xCCU);
    REQUIRE(parsed.info_length == ip_payload.size());
    for (std::size_t i = 0U; i < ip_payload.size(); ++i) {
        REQUIRE(parsed.info[i] == ip_payload[i]);
    }
    REQUIRE_FALSE(pipeline.pop_ui_frame(&parsed));

    const auto stats = pipeline.stats();
    REQUIRE(stats.ui_frames_valid == 1U);
    REQUIRE(stats.ui_frames_invalid == 0U);
    REQUIRE(stats.ui_frames_ipv4 == 1U);
    REQUIRE(stats.frame_decoder.frames_valid == 1U);
}

TEST_CASE("RX pipeline counts non-UI frames as parse-invalid", "[pr][pipeline]") {
    using prf::pr::tests::ax25_utils::AddressSpec;
    using prf::pr::tests::ax25_utils::build_ui_frame_no_fcs;
    using prf::pr::tests::ax25_utils::with_fcs;
    using prf::pr::tests::hdlc_utils::build_hdlc_frame_levels;

    prf::pr::RxPipeline pipeline;
    pipeline.reset();

    auto non_ui = build_ui_frame_no_fcs(
        AddressSpec{"QST", 0U, false},
        AddressSpec{"OK2XYZ", 2U, false},
        {},
        0xF0U,
        {0x41U});
    non_ui[14] = 0x13U;  // non-UI control

    const auto levels = build_hdlc_frame_levels(with_fcs(non_ui));
    for (const bool level : levels) {
        pipeline.process_level_bit(level);
    }

    prf::pr::ax25::ParsedUiFrame parsed{};
    REQUIRE_FALSE(pipeline.pop_ui_frame(&parsed));
    const auto stats = pipeline.stats();
    REQUIRE(stats.frame_decoder.frames_valid == 1U);
    REQUIRE(stats.ui_frames_valid == 0U);
    REQUIRE(stats.ui_frames_invalid == 1U);
}
