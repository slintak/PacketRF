#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "pr/limits.hpp"

/**
 * @file
 * @brief HDLC wire-bit decoder for packet-radio receive path.
 */

namespace prf::pr::hdlc {

/**
 * @namespace prf::pr::hdlc
 * @brief HDLC deframing primitives built on top of modem raw level bits.
 */

/**
 * @brief Frame boundary event emitted by @ref HdlcDecoder.
 */
enum class FrameEvent : std::uint8_t {
    kFrameStarted = 0,
    kFrameEnded = 1,
    kFrameAborted = 2,
};

/**
 * @brief One completed HDLC frame including trailing FCS bytes.
 */
struct DecodedFrame final {
    std::array<std::uint8_t, prf::pr::kMaxFrameBytesWithFcs> bytes{};
    std::size_t length{0U};
};

/**
 * @brief Streaming HDLC decoder.
 *
 * @details
 * Input contract:
 * - one raw NRZI wire level bit per symbol from modem (`process_level_bit()`).
 *
 * Output contract:
 * - frame boundary events (`pop_event()`),
 * - destuffed payload bytes between flags (`pop_byte()`), LSB-first.
 *
 * This stage intentionally stops before FCS validation.
 */
class HdlcDecoder final {
public:
    /**
     * @brief Reset all decode state and clear output queues.
     */
    void reset();

    /**
     * @brief Feed one raw channel level bit (NRZI level).
     */
    void process_level_bit(bool level_bit);

    /**
     * @brief Pop one decoded byte.
     * @return `true` if a byte was available.
     */
    [[nodiscard]] bool pop_byte(std::uint8_t* out_byte);

    /**
     * @brief Pop one frame event.
     * @return `true` if an event was available.
     */
    [[nodiscard]] bool pop_event(FrameEvent* out_event);

    /**
     * @brief Pop one completed HDLC frame.
     * @return `true` if a frame was available.
     *
     * The returned frame contains bytes exactly as transmitted between HDLC
     * flags (after NRZI decode and bit destuffing), including trailing FCS.
     */
    [[nodiscard]] bool pop_frame(DecodedFrame* out_frame);

private:
    static constexpr std::uint8_t kFlagByte = 0x7EU;
    static constexpr std::size_t kByteQueueCapacity = 1024U;
    static constexpr std::size_t kEventQueueCapacity = 64U;
    static constexpr std::size_t kFrameQueueCapacity = 8U;

    void start_frame();
    void end_frame();
    void abort_frame();
    void append_data_bit(bool bit);
    bool push_byte(std::uint8_t value);
    bool push_event(FrameEvent event);
    bool push_frame(const DecodedFrame& frame);

    bool have_prev_level_{false};
    bool prev_level_{true};
    bool in_frame_{false};

    std::uint8_t hunt_shift_{0U};
    std::size_t hunt_bits_{0U};
    std::size_t ones_count_{0U};
    std::size_t frame_byte_count_{0U};

    std::uint8_t current_byte_{0U};
    std::size_t current_bit_index_{0U};

    std::array<std::uint8_t, kByteQueueCapacity> byte_queue_{};
    std::size_t byte_read_{0U};
    std::size_t byte_write_{0U};
    std::size_t byte_count_{0U};

    std::array<FrameEvent, kEventQueueCapacity> event_queue_{};
    std::size_t event_read_{0U};
    std::size_t event_write_{0U};
    std::size_t event_count_{0U};

    DecodedFrame current_frame_{};
    std::array<DecodedFrame, kFrameQueueCapacity> frame_queue_{};
    std::size_t frame_read_{0U};
    std::size_t frame_write_{0U};
    std::size_t frame_count_{0U};
};

}  // namespace prf::pr::hdlc
