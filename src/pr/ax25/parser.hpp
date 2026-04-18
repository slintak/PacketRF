#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "pr/limits.hpp"

/**
 * @file
 * @brief AX.25 UI frame parser helpers.
 */

namespace prf::pr::ax25 {

/**
 * @brief One decoded AX.25 address field.
 */
struct Address final {
    std::array<char, 7U> callsign{};
    std::uint8_t callsign_length{0U};
    std::uint8_t ssid{0U};
    bool c_or_h{false};
};

/**
 * @brief Parsed AX.25 UI frame.
 */
struct ParsedUiFrame final {
    Address destination{};
    Address source{};
    std::array<Address, 8U> repeaters{};
    std::size_t repeater_count{0U};
    std::uint8_t control{0U};
    std::uint8_t pid{0U};
    std::array<std::uint8_t, prf::pr::kMaxFrameBytes> info{};
    std::size_t info_length{0U};
};

/**
 * @brief Parse failure reason for @ref parse_ui_frame.
 */
enum class ParseError : std::uint8_t {
    kNone = 0,
    kTooShort = 1,
    kAddressFieldMalformed = 2,
    kTooManyRepeaters = 3,
    kNotUiControl = 4,
    kMissingPid = 5,
    kInfoTooLong = 6,
};

/**
 * @brief Parse raw AX.25 frame bytes (without FCS) as UI frame.
 *
 * @param raw_frame AX.25 bytes without trailing FCS.
 * @param[out] out Parsed frame destination.
 * @param[out] out_error Parse failure details on error.
 * @return `true` on successful parse and UI control validation.
 */
[[nodiscard]] bool parse_ui_frame(
    std::span<const std::uint8_t> raw_frame,
    ParsedUiFrame* out,
    ParseError* out_error);

/**
 * @brief Return `true` if PID indicates IPv4 payload.
 */
[[nodiscard]] constexpr bool pid_is_ipv4(const std::uint8_t pid) {
    return pid == 0xCCU;
}

}  // namespace prf::pr::ax25
