#pragma once

#include <cstddef>
#include <cstdint>

/**
 * @file
 * @brief Shared Packet Radio limits used by PR transport layers.
 */

namespace prf::pr {

/**
 * @namespace prf::pr
 * @brief Packet Radio transport namespace.
 *
 * Owns modem, framing and AX.25 helper code for the packet-radio path.
 * Phase 1 contains only AFSK RX building blocks and related limits.
 */

/**
 * Maximum deframed AX.25 frame size including trailing FCS bytes.
 *
 * This bound is used for fixed-size buffer planning in later HDLC/AX.25
 * stages. Keeping it explicit avoids accidental oversized allocations.
 */
inline constexpr std::size_t kMaxFrameBytesWithFcs = 330U;

/**
 * Maximum deframed AX.25 frame size without trailing FCS bytes.
 *
 * Equal to @ref kMaxFrameBytesWithFcs minus two FCS bytes.
 */
inline constexpr std::size_t kMaxFrameBytes = 328U;

}  // namespace prf::pr
