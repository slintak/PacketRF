#pragma once

#include <cstddef>
#include <cstdint>

namespace npr::rf {

/// Number of bytes in NPR fixed-width callsign field.
constexpr size_t kCallsignFieldBytes = 16u;
/// Number of bytes reserved for deterministic per-device prefix.
constexpr size_t kCallsignPrefixBytes = 2u;
/// Maximum user-editable suffix length (excluding prefix and terminator).
constexpr size_t kCallsignSuffixMaxLen = 13u;

/// Extracts human-entered callsign suffix from NPR field bytes 2..15.
/// @param callsign_field Pointer to 16-byte NPR callsign field.
/// @param out_suffix Output C-string buffer for suffix text.
/// @param out_size Capacity of @p out_suffix in bytes.
/// @return `true` when extraction succeeded and output is NUL-terminated.
bool callsign_suffix_from_field(const uint8_t* callsign_field, char* out_suffix, size_t out_size);

/// Converts raw suffix bytes to printable display form (`?` for non-printables).
/// @param raw_suffix Input NUL-terminated suffix.
/// @param out_display Output display buffer.
/// @param out_size Capacity of @p out_display.
void callsign_suffix_to_display(const char* raw_suffix, char* out_display, size_t out_size);

/// Builds NPR callsign field as `[prefix0, prefix1, suffix..., zero padding]`.
/// @param prefix Two-byte stable prefix.
/// @param suffix User-configured suffix string.
/// @param out_field Output 16-byte NPR callsign field.
void build_callsign_field(const uint8_t prefix[2], const char* suffix, uint8_t out_field[kCallsignFieldBytes]);

/// Compares local callsign suffix with suffix encoded in NPR callsign field.
/// @return `true` when suffix values match.
bool callsign_suffix_matches_field(const char* local_suffix, const uint8_t* callsign_field);

/// Compares full local identity (prefix+suffix) with encoded NPR callsign field.
/// @return `true` when full 16-byte callsign field matches local identity.
bool callsign_identity_matches_field(
    const uint8_t local_prefix[2],
    const char* local_suffix,
    const uint8_t* callsign_field
);

/// Injected callback that reads 8-byte unique device identifier.
using DeviceIdReaderFn = bool (*)(uint8_t out_device_id_8[8]);

/// Derives stable non-zero 2-byte callsign prefix from 8-byte device id.
/// Device-id source is injected (HAL on target, mock in tests).
/// @param out_prefix Output two-byte prefix.
/// @param read_device_id Callback that provides 8-byte unique id.
/// @return `true` when prefix derivation succeeded.
bool derive_callsign_prefix(uint8_t out_prefix[2], DeviceIdReaderFn read_device_id);

}  // namespace npr::rf
