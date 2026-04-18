#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

/**
 * @file
 * @brief AX.25 FCS (Frame Check Sequence) helpers (CRC-16/CCITT, reflected form).
 */
namespace prf::pr::ax25 {

/**
 * @brief Compute AX.25 FCS over frame bytes.
 *
 * @param bytes AX.25 frame bytes without trailing FCS field.
 * @return FCS value in host endianness. On-wire order is little-endian.
 */
[[nodiscard]] std::uint16_t compute_fcs(std::span<const std::uint8_t> bytes);

/**
 * @brief Validate trailing FCS for a frame that includes FCS bytes.
 *
 * @param bytes_with_fcs AX.25 frame bytes including trailing 2-byte FCS.
 * @return `true` if FCS is valid.
 */
[[nodiscard]] bool validate_fcs(std::span<const std::uint8_t> bytes_with_fcs);

}  // namespace prf::pr::ax25
