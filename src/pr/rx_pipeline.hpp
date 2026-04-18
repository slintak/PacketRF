#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "pr/afsk/decoder.hpp"
#include "pr/ax25/frame_decoder.hpp"
#include "pr/ax25/parser.hpp"

/**
 * @file
 * @brief End-to-end receive pipeline from PCM samples to parsed AX.25 UI frames.
 */

namespace prf::pr {

/**
 * @brief Runtime statistics for @ref RxPipeline.
 */
struct RxPipelineStats final {
    RxQualityStats afsk{};
    ax25::FrameDecoderStats frame_decoder{};
    std::uint64_t ui_frames_valid{0U};
    std::uint64_t ui_frames_invalid{0U};
    std::uint64_t ui_frames_ipv4{0U};
    std::uint64_t output_overflow{0U};
};

/**
 * @brief Packet-radio RX pipeline (AFSK -> HDLC -> AX.25 UI parser).
 */
class RxPipeline final {
public:
    void reset();
    [[nodiscard]] bool set_sample_rate(std::uint32_t sample_rate_hz);
    [[nodiscard]] bool set_mode(PacketRadioMode mode);
    void process_level_bit(bool level_bit);
    void process_sample(std::int16_t sample);
    void process_block(std::span<const std::int16_t> samples);
    [[nodiscard]] bool pop_ui_frame(ax25::ParsedUiFrame* out_frame);
    [[nodiscard]] RxPipelineStats stats() const;

private:
    static constexpr std::size_t kUiQueueCapacity = 8U;

    void drain_levels();
    void drain_raw_frames();
    bool push_ui_frame(const ax25::ParsedUiFrame& frame);

    Afsk1200Decoder afsk_{};
    ax25::FrameDecoder frames_{};
    std::array<ax25::ParsedUiFrame, kUiQueueCapacity> ui_queue_{};
    std::size_t ui_read_{0U};
    std::size_t ui_write_{0U};
    std::size_t ui_count_{0U};
    std::uint64_t ui_frames_valid_{0U};
    std::uint64_t ui_frames_invalid_{0U};
    std::uint64_t ui_frames_ipv4_{0U};
    std::uint64_t output_overflow_{0U};
};

}  // namespace prf::pr
