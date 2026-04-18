#include "pr/ax25/parser.hpp"

namespace prf::pr::ax25 {

namespace {

bool decode_address_octets(const std::uint8_t* const in, Address* const out, bool* const out_last) {
    if (in == nullptr || out == nullptr || out_last == nullptr) {
        return false;
    }

    out->callsign.fill('\0');
    out->callsign_length = 0U;
    for (std::size_t i = 0U; i < 6U; ++i) {
        const std::uint8_t shifted = static_cast<std::uint8_t>(in[i] >> 1U);
        const char ch = static_cast<char>(shifted);
        if (ch == ' ') {
            continue;
        }
        if (out->callsign_length < 6U) {
            out->callsign[out->callsign_length] = ch;
            ++out->callsign_length;
        }
    }

    const std::uint8_t ssid_byte = in[6];
    out->ssid = static_cast<std::uint8_t>((ssid_byte >> 1U) & 0x0FU);
    out->c_or_h = (ssid_byte & 0x80U) != 0U;
    *out_last = (ssid_byte & 0x01U) != 0U;
    return true;
}

void set_error(ParseError* const out_error, const ParseError error) {
    if (out_error != nullptr) {
        *out_error = error;
    }
}

}  // namespace

bool parse_ui_frame(
    const std::span<const std::uint8_t> raw_frame,
    ParsedUiFrame* const out,
    ParseError* const out_error) {
    set_error(out_error, ParseError::kNone);
    if (out == nullptr) {
        set_error(out_error, ParseError::kTooShort);
        return false;
    }
    *out = {};

    if (raw_frame.size() < 15U) {
        set_error(out_error, ParseError::kTooShort);
        return false;
    }

    std::size_t cursor = 0U;
    bool last = false;
    if (!decode_address_octets(raw_frame.data() + cursor, &out->destination, &last) || last) {
        set_error(out_error, ParseError::kAddressFieldMalformed);
        return false;
    }
    cursor += 7U;

    if (cursor + 7U > raw_frame.size()) {
        set_error(out_error, ParseError::kAddressFieldMalformed);
        return false;
    }
    if (!decode_address_octets(raw_frame.data() + cursor, &out->source, &last)) {
        set_error(out_error, ParseError::kAddressFieldMalformed);
        return false;
    }
    cursor += 7U;

    while (!last) {
        if (out->repeater_count >= out->repeaters.size()) {
            set_error(out_error, ParseError::kTooManyRepeaters);
            return false;
        }
        if (cursor + 7U > raw_frame.size()) {
            set_error(out_error, ParseError::kAddressFieldMalformed);
            return false;
        }
        if (!decode_address_octets(raw_frame.data() + cursor, &out->repeaters[out->repeater_count], &last)) {
            set_error(out_error, ParseError::kAddressFieldMalformed);
            return false;
        }
        ++out->repeater_count;
        cursor += 7U;
    }

    if (cursor >= raw_frame.size()) {
        set_error(out_error, ParseError::kTooShort);
        return false;
    }
    out->control = raw_frame[cursor];
    ++cursor;
    if (out->control != 0x03U) {
        set_error(out_error, ParseError::kNotUiControl);
        return false;
    }

    if (cursor >= raw_frame.size()) {
        set_error(out_error, ParseError::kMissingPid);
        return false;
    }
    out->pid = raw_frame[cursor];
    ++cursor;

    const std::size_t info_len = raw_frame.size() - cursor;
    if (info_len > out->info.size()) {
        set_error(out_error, ParseError::kInfoTooLong);
        return false;
    }
    out->info_length = info_len;
    for (std::size_t i = 0U; i < info_len; ++i) {
        out->info[i] = raw_frame[cursor + i];
    }
    return true;
}

}  // namespace prf::pr::ax25
