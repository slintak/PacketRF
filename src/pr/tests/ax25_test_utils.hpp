#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "pr/ax25/fcs.hpp"
#include "pr/tests/hdlc_test_utils.hpp"

namespace prf::pr::tests::ax25_utils {

struct AddressSpec final {
    std::string callsign{};
    std::uint8_t ssid{0U};
    bool c_or_h{false};
};

inline std::array<std::uint8_t, 7U> encode_address(
    const AddressSpec& spec,
    const bool last) {
    std::array<std::uint8_t, 7U> out{};
    for (std::size_t i = 0U; i < 6U; ++i) {
        char ch = ' ';
        if (i < spec.callsign.size()) {
            ch = spec.callsign[i];
        }
        out[i] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(ch) << 1U);
    }
    out[6] = static_cast<std::uint8_t>(
        0x60U |
        ((spec.ssid & 0x0FU) << 1U) |
        (last ? 0x01U : 0x00U) |
        (spec.c_or_h ? 0x80U : 0x00U));
    return out;
}

inline std::vector<std::uint8_t> build_ui_frame_no_fcs(
    const AddressSpec& destination,
    const AddressSpec& source,
    const std::vector<AddressSpec>& repeaters,
    const std::uint8_t pid,
    const std::vector<std::uint8_t>& info) {
    std::vector<std::uint8_t> frame;
    frame.reserve(16U + repeaters.size() * 7U + info.size());

    const bool source_is_last = repeaters.empty();
    const auto dst = encode_address(destination, false);
    const auto src = encode_address(source, source_is_last);
    frame.insert(frame.end(), dst.begin(), dst.end());
    frame.insert(frame.end(), src.begin(), src.end());

    for (std::size_t i = 0U; i < repeaters.size(); ++i) {
        const bool last = (i + 1U) == repeaters.size();
        const auto rep = encode_address(repeaters[i], last);
        frame.insert(frame.end(), rep.begin(), rep.end());
    }

    frame.push_back(0x03U);
    frame.push_back(pid);
    frame.insert(frame.end(), info.begin(), info.end());
    return frame;
}

inline std::vector<std::uint8_t> with_fcs(const std::vector<std::uint8_t>& payload) {
    std::vector<std::uint8_t> out = payload;
    const std::uint16_t fcs = prf::pr::ax25::compute_fcs(payload);
    out.push_back(static_cast<std::uint8_t>(fcs & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((fcs >> 8U) & 0xFFU));
    return out;
}

inline std::vector<bool> build_wire_levels_with_fcs(
    const std::vector<std::uint8_t>& frame_no_fcs) {
    return prf::pr::tests::hdlc_utils::build_hdlc_frame_levels(with_fcs(frame_no_fcs));
}

}  // namespace prf::pr::tests::ax25_utils
