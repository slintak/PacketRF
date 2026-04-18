#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace prf::pr::tests::hdlc_utils {

inline std::vector<bool> bytes_to_lsb_bits(const std::vector<std::uint8_t>& bytes) {
    std::vector<bool> bits;
    bits.reserve(bytes.size() * 8U);
    for (const std::uint8_t byte : bytes) {
        for (std::size_t bit = 0U; bit < 8U; ++bit) {
            bits.push_back((byte & (1U << bit)) != 0U);
        }
    }
    return bits;
}

inline std::vector<bool> hdlc_bitstuff(const std::vector<bool>& bits) {
    std::vector<bool> out;
    out.reserve(bits.size() + bits.size() / 5U + 8U);
    std::size_t ones = 0U;
    for (const bool bit : bits) {
        out.push_back(bit);
        if (bit) {
            ++ones;
            if (ones == 5U) {
                out.push_back(false);
                ones = 0U;
            }
        } else {
            ones = 0U;
        }
    }
    return out;
}

inline std::vector<bool> nrzi_encode(const std::vector<bool>& bits, bool initial_level) {
    std::vector<bool> levels;
    levels.reserve(bits.size());
    bool level = initial_level;
    for (const bool bit : bits) {
        if (!bit) {
            level = !level;
        }
        levels.push_back(level);
    }
    return levels;
}

inline std::vector<bool> build_hdlc_frame_levels(const std::vector<std::uint8_t>& bytes_between_flags) {
    const std::vector<bool> flag_bits = {false, true, true, true, true, true, true, false};
    std::vector<bool> bits;
    bits.insert(bits.end(), flag_bits.begin(), flag_bits.end());
    const auto stuffed = hdlc_bitstuff(bytes_to_lsb_bits(bytes_between_flags));
    bits.insert(bits.end(), stuffed.begin(), stuffed.end());
    bits.insert(bits.end(), flag_bits.begin(), flag_bits.end());
    return nrzi_encode(bits, true);
}

}  // namespace prf::pr::tests::hdlc_utils
