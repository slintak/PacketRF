#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "pr/hdlc/decoder.hpp"
#include "pr/limits.hpp"

/**
 * @file
 * @brief AX.25 raw-frame decoder on top of HDLC deframed bytes.
 */

namespace prf::pr::ax25 {

/**
 * @brief One validated AX.25 frame without trailing FCS bytes.
 */
struct RawFrame final {
    std::array<std::uint8_t, prf::pr::kMaxFrameBytes> bytes{};
    std::size_t length{0U};
};

/**
 * @brief Receiver statistics for AX.25 frame validation stage.
 */
struct FrameDecoderStats final {
    std::uint64_t frames_seen{0U};
    std::uint64_t frames_valid{0U};
    std::uint64_t frames_invalid_fcs{0U};
    std::uint64_t frames_too_short{0U};
    std::uint64_t frames_too_long{0U};
    std::uint64_t output_overflow{0U};
};

/**
 * @brief AX.25 frame decoder with FCS validation.
 *
 * @details
 * Feeds raw NRZI level bits into HDLC, collects completed HDLC frames,
 * validates trailing FCS and emits raw AX.25 frame bytes without FCS.
 */
class FrameDecoder final {
public:
    void reset();
    void process_level_bit(bool level_bit);
    [[nodiscard]] bool pop_frame(RawFrame* out_frame);
    [[nodiscard]] FrameDecoderStats stats() const;

private:
    static constexpr std::size_t kOutputQueueCapacity = 8U;

    bool push_frame(const RawFrame& frame);
    void drain_hdlc_frames();

    prf::pr::hdlc::HdlcDecoder hdlc_{};
    std::array<RawFrame, kOutputQueueCapacity> output_queue_{};
    std::size_t output_read_{0U};
    std::size_t output_write_{0U};
    std::size_t output_count_{0U};
    FrameDecoderStats stats_{};
};

}  // namespace prf::pr::ax25
