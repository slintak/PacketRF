#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "cbor/value.hpp"

namespace prf::cbor {

/// String-keyed map used by persistent configuration sections.
using StringKeyValueMap = std::vector<std::pair<std::string, Value>>;

/// Unsigned-integer-keyed map used by compact management messages.
using UnsignedKeyValueMap = std::vector<std::pair<uint64_t, Value>>;

/// Encodes a string-keyed CBOR map in entry order provided by caller.
bool encode_string_map(const StringKeyValueMap& entries, std::vector<uint8_t>* out_bytes);

/// Appends a finite string-keyed map header with the specified entry count.
///
/// This helper is useful when callers need to build a CBOR map incrementally
/// without first materializing a second temporary container with all entries.
bool append_string_map_header(size_t entry_count, std::vector<uint8_t>* out_bytes);

/// Appends a CBOR text string value.
bool append_text_string(std::string_view value, std::vector<uint8_t>* out_bytes);

/// Appends a scalar value from the supported embedded CBOR subset.
bool append_value(const Value& value, std::vector<uint8_t>* out_bytes);

/// Decodes a string-keyed CBOR map.
///
/// Returns false when payload is not a valid finite map, when any key is not text,
/// or when any value is outside the supported scalar subset.
bool decode_string_map(const std::vector<uint8_t>& bytes, StringKeyValueMap* out_entries);

/// Encodes an unsigned-keyed CBOR map in deterministic canonical order.
///
/// Canonical order for unsigned integer keys is ascending numeric order.
bool encode_unsigned_map_canonical(const UnsignedKeyValueMap& entries, std::vector<uint8_t>* out_bytes);

/// Decodes an unsigned-keyed CBOR map.
///
/// Returns false when payload is not a valid finite map, when any key is not
/// unsigned integer, or when any value is outside the supported scalar subset.
bool decode_unsigned_map(const std::vector<uint8_t>& bytes, UnsignedKeyValueMap* out_entries);

}  // namespace prf::cbor
