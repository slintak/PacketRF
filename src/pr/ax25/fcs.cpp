#include "pr/ax25/fcs.hpp"

namespace prf::pr::ax25 {

std::uint16_t compute_fcs(const std::span<const std::uint8_t> bytes) {
    std::uint16_t crc = 0xFFFFU;
    for (const std::uint8_t value : bytes) {
        crc ^= value;
        for (std::uint8_t i = 0U; i < 8U; ++i) {
            if ((crc & 0x0001U) != 0U) {
                crc = static_cast<std::uint16_t>((crc >> 1U) ^ 0x8408U);
            } else {
                crc = static_cast<std::uint16_t>(crc >> 1U);
            }
        }
    }
    return static_cast<std::uint16_t>(~crc);
}

bool validate_fcs(const std::span<const std::uint8_t> bytes_with_fcs) {
    if (bytes_with_fcs.size() < 2U) {
        return false;
    }
    const std::size_t payload_length = bytes_with_fcs.size() - 2U;
    const std::uint16_t expected = compute_fcs(bytes_with_fcs.first(payload_length));
    const std::uint16_t actual = static_cast<std::uint16_t>(
        bytes_with_fcs[payload_length] |
        (static_cast<std::uint16_t>(bytes_with_fcs[payload_length + 1U]) << 8U));
    return expected == actual;
}

}  // namespace prf::pr::ax25
