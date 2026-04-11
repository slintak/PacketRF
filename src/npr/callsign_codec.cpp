#include "npr/callsign_codec.hpp"

#include <cctype>
#include <cstring>

namespace npr::rf {

bool callsign_suffix_from_field(const uint8_t* const callsign_field, char* const out_suffix, const size_t out_size) {
    if (callsign_field == nullptr || out_suffix == nullptr || out_size == 0u) {
        return false;
    }
    out_suffix[0] = '\0';

    size_t wr = 0u;
    for (size_t i = kCallsignPrefixBytes; i < kCallsignFieldBytes && (wr + 1u) < out_size; ++i) {
        const char c = static_cast<char>(callsign_field[i]);
        if (c == '\0') {
            break;
        }
        out_suffix[wr++] = c;
    }
    out_suffix[wr] = '\0';
    return true;
}

void callsign_suffix_to_display(const char* const raw_suffix, char* const out_display, const size_t out_size) {
    if (out_display == nullptr || out_size == 0u) {
        return;
    }
    out_display[0] = '\0';
    if (raw_suffix == nullptr) {
        return;
    }

    size_t wr = 0u;
    while (raw_suffix[wr] != '\0' && (wr + 1u) < out_size) {
        const unsigned char c = static_cast<unsigned char>(raw_suffix[wr]);
        out_display[wr] = std::isprint(c) ? static_cast<char>(c) : '?';
        ++wr;
    }
    out_display[wr] = '\0';
}

void build_callsign_field(const uint8_t prefix[2], const char* const suffix, uint8_t out_field[kCallsignFieldBytes]) {
    if (prefix == nullptr || out_field == nullptr) {
        return;
    }

    std::memset(out_field, 0, kCallsignFieldBytes);
    out_field[0] = prefix[0];
    out_field[1] = prefix[1];
    if (suffix == nullptr) {
        return;
    }

    size_t suffix_len = 0u;
    while (suffix_len < kCallsignSuffixMaxLen && suffix[suffix_len] != '\0') {
        ++suffix_len;
    }
    std::memcpy(out_field + kCallsignPrefixBytes, suffix, suffix_len);
}

bool callsign_suffix_matches_field(const char* const local_suffix, const uint8_t* const callsign_field) {
    if (local_suffix == nullptr || callsign_field == nullptr) {
        return false;
    }

    char remote_suffix[kCallsignFieldBytes + 1u]{};
    if (!callsign_suffix_from_field(callsign_field, remote_suffix, sizeof(remote_suffix))) {
        return false;
    }
    return std::strncmp(remote_suffix, local_suffix, kCallsignSuffixMaxLen) == 0;
}

bool callsign_identity_matches_field(
    const uint8_t local_prefix[2],
    const char* const local_suffix,
    const uint8_t* const callsign_field
) {
    if (local_prefix == nullptr || local_suffix == nullptr || callsign_field == nullptr) {
        return false;
    }
    uint8_t local_field[kCallsignFieldBytes]{};
    build_callsign_field(local_prefix, local_suffix, local_field);
    return std::memcmp(local_field, callsign_field, kCallsignFieldBytes) == 0;
}

bool derive_callsign_prefix(uint8_t out_prefix[2], const DeviceIdReaderFn read_device_id) {
    if (out_prefix == nullptr || read_device_id == nullptr) {
        return false;
    }

    uint8_t device_id[8]{};
    if (!read_device_id(device_id)) {
        return false;
    }

    const auto nonzero_mix = [](const uint8_t a, const uint8_t b, const uint8_t salt) -> uint8_t {
        uint8_t value = static_cast<uint8_t>((static_cast<uint16_t>(a) * 131u) ^ (static_cast<uint16_t>(b) * 17u) ^ salt);
        if (value == 0u) {
            value = static_cast<uint8_t>(salt | 0x01u);
        }
        return value;
    };

    out_prefix[0] = device_id[6u];
    out_prefix[1] = device_id[7u];
    if (out_prefix[0] == 0u) {
        out_prefix[0] = nonzero_mix(device_id[0u], device_id[2u], 0x53u);
    }
    if (out_prefix[1] == 0u) {
        out_prefix[1] = nonzero_mix(device_id[1u], device_id[3u], 0xA7u);
    }
    return true;
}

}  // namespace npr::rf
