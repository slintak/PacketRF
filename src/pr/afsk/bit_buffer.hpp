#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

/**
 * @file
 * @brief Fixed-size bit ring buffer used by the AFSK decoder output path.
 */

namespace prf::pr::afsk {

/**
 * @namespace prf::pr::afsk
 * @brief AFSK1200 modem components.
 *
 * Contains DSP and lightweight buffering primitives for packet-radio audio
 * demodulation.
 */

/**
 * Fixed-size ring buffer for recovered modem bits.
 *
 * The implementation stores bits packed into bytes and performs no dynamic
 * allocation. It is intended for steady-state embedded paths where heap use is
 * forbidden.
 */
class BitBuffer final {
public:
    /**
     * Maximum number of bits that can be queued.
     */
    static constexpr std::size_t kCapacityBits = 8192U;

    /**
     * Internal packed storage size in bytes.
     */
    static constexpr std::size_t kCapacityBytes = kCapacityBits / 8U;

    /**
     * @brief Clear all queued bits and reset cursor state.
     */
    void clear();

    /**
     * @brief Push one recovered bit to the queue tail.
     * @param bit Bit value to enqueue.
     * @return `true` if enqueued, `false` if the queue is full.
     */
    [[nodiscard]] bool push(bool bit);

    /**
     * @brief Pop one bit from the queue head.
     * @param[out] out_bit Destination for the popped bit.
     * @return `true` on success, `false` if queue is empty or output pointer is null.
     */
    [[nodiscard]] bool pop(bool* out_bit);

    /**
     * @brief Query the current queued bit count.
     */
    [[nodiscard]] std::size_t size() const;

private:
    static constexpr std::size_t kMask = kCapacityBits - 1U;

    std::array<std::uint8_t, kCapacityBytes> data_{};
    std::size_t read_index_bits_{0U};
    std::size_t write_index_bits_{0U};
    std::size_t count_bits_{0U};
};

}  // namespace prf::pr::afsk
