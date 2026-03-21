#include "cbor/cbor.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace prf::cbor {

namespace {

constexpr uint8_t kMajorUnsigned = 0u;
constexpr uint8_t kMajorNegative = 1u;
constexpr uint8_t kMajorBytes = 2u;
constexpr uint8_t kMajorText = 3u;
constexpr uint8_t kMajorMap = 5u;
constexpr uint8_t kMajorSimple = 7u;

constexpr uint8_t kSimpleFalse = 20u;
constexpr uint8_t kSimpleTrue = 21u;
constexpr uint8_t kSimpleFloat32 = 26u;
constexpr uint8_t kSimpleFloat64 = 27u;

void append_u16_be(const uint16_t value, std::vector<uint8_t>* const out) {
    out->push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
    out->push_back(static_cast<uint8_t>(value & 0xFFu));
}

void append_u32_be(const uint32_t value, std::vector<uint8_t>* const out) {
    out->push_back(static_cast<uint8_t>((value >> 24) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 16) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
    out->push_back(static_cast<uint8_t>(value & 0xFFu));
}

void append_u64_be(const uint64_t value, std::vector<uint8_t>* const out) {
    out->push_back(static_cast<uint8_t>((value >> 56) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 48) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 40) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 32) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 24) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 16) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
    out->push_back(static_cast<uint8_t>(value & 0xFFu));
}

void append_type_and_length(const uint8_t major, const uint64_t value, std::vector<uint8_t>* const out) {
    if (value <= 23u) {
        out->push_back(static_cast<uint8_t>((major << 5) | static_cast<uint8_t>(value)));
        return;
    }
    if (value <= std::numeric_limits<uint8_t>::max()) {
        out->push_back(static_cast<uint8_t>((major << 5) | 24u));
        out->push_back(static_cast<uint8_t>(value));
        return;
    }
    if (value <= std::numeric_limits<uint16_t>::max()) {
        out->push_back(static_cast<uint8_t>((major << 5) | 25u));
        append_u16_be(static_cast<uint16_t>(value), out);
        return;
    }
    if (value <= std::numeric_limits<uint32_t>::max()) {
        out->push_back(static_cast<uint8_t>((major << 5) | 26u));
        append_u32_be(static_cast<uint32_t>(value), out);
        return;
    }
    out->push_back(static_cast<uint8_t>((major << 5) | 27u));
    append_u64_be(value, out);
}

void append_text_bytes(std::string_view value, std::vector<uint8_t>* const out) {
    append_type_and_length(kMajorText, static_cast<uint64_t>(value.size()), out);
    out->insert(out->end(), value.begin(), value.end());
}

void append_bytes(const std::vector<uint8_t>& value, std::vector<uint8_t>* const out) {
    append_type_and_length(kMajorBytes, static_cast<uint64_t>(value.size()), out);
    out->insert(out->end(), value.begin(), value.end());
}

void append_double(const double value, std::vector<uint8_t>* const out) {
    uint64_t bits = 0u;
    static_assert(sizeof(bits) == sizeof(value), "double bitcast expects 64-bit double");
    std::memcpy(&bits, &value, sizeof(bits));
    out->push_back(static_cast<uint8_t>((kMajorSimple << 5) | kSimpleFloat64));
    append_u64_be(bits, out);
}

bool read_u8(const std::vector<uint8_t>& in, size_t* const cursor, uint8_t* const out_value) {
    if (cursor == nullptr || out_value == nullptr || *cursor >= in.size()) {
        return false;
    }
    *out_value = in[*cursor];
    *cursor += 1u;
    return true;
}

bool read_exact(const std::vector<uint8_t>& in, size_t* const cursor, uint8_t* const out, const size_t size) {
    if (cursor == nullptr || out == nullptr) {
        return false;
    }
    if (*cursor > in.size() || (in.size() - *cursor) < size) {
        return false;
    }
    std::memcpy(out, in.data() + *cursor, size);
    *cursor += size;
    return true;
}

bool decode_additional_as_u64(
    const std::vector<uint8_t>& in,
    size_t* const cursor,
    const uint8_t additional,
    uint64_t* const out_value
) {
    if (out_value == nullptr || cursor == nullptr) {
        return false;
    }
    if (additional <= 23u) {
        *out_value = additional;
        return true;
    }
    if (additional == 24u) {
        uint8_t value = 0u;
        if (!read_u8(in, cursor, &value)) {
            return false;
        }
        *out_value = value;
        return true;
    }
    if (additional == 25u) {
        uint8_t raw[2]{};
        if (!read_exact(in, cursor, raw, sizeof(raw))) {
            return false;
        }
        *out_value = static_cast<uint64_t>((static_cast<uint16_t>(raw[0]) << 8) | static_cast<uint16_t>(raw[1]));
        return true;
    }
    if (additional == 26u) {
        uint8_t raw[4]{};
        if (!read_exact(in, cursor, raw, sizeof(raw))) {
            return false;
        }
        *out_value = (static_cast<uint64_t>(raw[0]) << 24) | (static_cast<uint64_t>(raw[1]) << 16) |
                     (static_cast<uint64_t>(raw[2]) << 8) | static_cast<uint64_t>(raw[3]);
        return true;
    }
    if (additional == 27u) {
        uint8_t raw[8]{};
        if (!read_exact(in, cursor, raw, sizeof(raw))) {
            return false;
        }
        *out_value = (static_cast<uint64_t>(raw[0]) << 56) | (static_cast<uint64_t>(raw[1]) << 48) |
                     (static_cast<uint64_t>(raw[2]) << 40) | (static_cast<uint64_t>(raw[3]) << 32) |
                     (static_cast<uint64_t>(raw[4]) << 24) | (static_cast<uint64_t>(raw[5]) << 16) |
                     (static_cast<uint64_t>(raw[6]) << 8) | static_cast<uint64_t>(raw[7]);
        return true;
    }
    return false;
}

bool decode_text(const std::vector<uint8_t>& in, size_t* const cursor, std::string* const out) {
    uint8_t head = 0u;
    if (!read_u8(in, cursor, &head)) {
        return false;
    }
    const uint8_t major = static_cast<uint8_t>(head >> 5);
    const uint8_t additional = static_cast<uint8_t>(head & 0x1Fu);
    if (major != kMajorText) {
        return false;
    }
    uint64_t size = 0u;
    if (!decode_additional_as_u64(in, cursor, additional, &size)) {
        return false;
    }
    if (size > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        return false;
    }
    const size_t size_sz = static_cast<size_t>(size);
    if (*cursor > in.size() || (in.size() - *cursor) < size_sz) {
        return false;
    }
    out->assign(reinterpret_cast<const char*>(in.data() + *cursor), size_sz);
    *cursor += size_sz;
    return true;
}

bool decode_unsigned(const std::vector<uint8_t>& in, size_t* const cursor, uint64_t* const out_value) {
    uint8_t head = 0u;
    if (!read_u8(in, cursor, &head)) {
        return false;
    }
    const uint8_t major = static_cast<uint8_t>(head >> 5);
    const uint8_t additional = static_cast<uint8_t>(head & 0x1Fu);
    if (major != kMajorUnsigned) {
        return false;
    }
    return decode_additional_as_u64(in, cursor, additional, out_value);
}

bool decode_value(const std::vector<uint8_t>& in, size_t* const cursor, Value* const out) {
    if (cursor == nullptr || out == nullptr || *cursor >= in.size()) {
        return false;
    }

    const uint8_t head = in[*cursor];
    *cursor += 1u;
    const uint8_t major = static_cast<uint8_t>(head >> 5);
    const uint8_t additional = static_cast<uint8_t>(head & 0x1Fu);

    if (major == kMajorUnsigned) {
        uint64_t value = 0u;
        if (!decode_additional_as_u64(in, cursor, additional, &value)) {
            return false;
        }
        *out = Value(value);
        return true;
    }
    if (major == kMajorNegative) {
        uint64_t encoded = 0u;
        if (!decode_additional_as_u64(in, cursor, additional, &encoded)) {
            return false;
        }
        const uint64_t max_encoded = static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 1u;
        if (encoded > max_encoded) {
            return false;
        }
        const int64_t value = (encoded == max_encoded)
                                  ? std::numeric_limits<int64_t>::min()
                                  : static_cast<int64_t>(-1 - static_cast<int64_t>(encoded));
        *out = Value(value);
        return true;
    }
    if (major == kMajorBytes) {
        uint64_t size = 0u;
        if (!decode_additional_as_u64(in, cursor, additional, &size)) {
            return false;
        }
        if (size > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
            return false;
        }
        const size_t size_sz = static_cast<size_t>(size);
        if (*cursor > in.size() || (in.size() - *cursor) < size_sz) {
            return false;
        }
        std::vector<uint8_t> bytes{};
        bytes.assign(
            in.begin() + static_cast<std::ptrdiff_t>(*cursor),
            in.begin() + static_cast<std::ptrdiff_t>(*cursor + size_sz)
        );
        *cursor += size_sz;
        *out = Value(std::move(bytes));
        return true;
    }
    if (major == kMajorText) {
        uint64_t size = 0u;
        if (!decode_additional_as_u64(in, cursor, additional, &size)) {
            return false;
        }
        if (size > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
            return false;
        }
        const size_t size_sz = static_cast<size_t>(size);
        if (*cursor > in.size() || (in.size() - *cursor) < size_sz) {
            return false;
        }
        std::string text(reinterpret_cast<const char*>(in.data() + *cursor), size_sz);
        *cursor += size_sz;
        *out = Value(std::move(text));
        return true;
    }
    if (major == kMajorSimple) {
        if (additional == kSimpleFalse) {
            *out = Value(false);
            return true;
        }
        if (additional == kSimpleTrue) {
            *out = Value(true);
            return true;
        }
        if (additional == kSimpleFloat32) {
            uint8_t raw[4]{};
            if (!read_exact(in, cursor, raw, sizeof(raw))) {
                return false;
            }
            const uint32_t bits = (static_cast<uint32_t>(raw[0]) << 24) | (static_cast<uint32_t>(raw[1]) << 16) |
                                  (static_cast<uint32_t>(raw[2]) << 8) | static_cast<uint32_t>(raw[3]);
            float v32 = 0.0f;
            std::memcpy(&v32, &bits, sizeof(v32));
            *out = Value(static_cast<double>(v32));
            return true;
        }
        if (additional == kSimpleFloat64) {
            uint8_t raw[8]{};
            if (!read_exact(in, cursor, raw, sizeof(raw))) {
                return false;
            }
            const uint64_t bits = (static_cast<uint64_t>(raw[0]) << 56) | (static_cast<uint64_t>(raw[1]) << 48) |
                                  (static_cast<uint64_t>(raw[2]) << 40) | (static_cast<uint64_t>(raw[3]) << 32) |
                                  (static_cast<uint64_t>(raw[4]) << 24) | (static_cast<uint64_t>(raw[5]) << 16) |
                                  (static_cast<uint64_t>(raw[6]) << 8) | static_cast<uint64_t>(raw[7]);
            double v64 = 0.0;
            std::memcpy(&v64, &bits, sizeof(v64));
            *out = Value(v64);
            return true;
        }
    }
    return false;
}

void append_scalar_value(const Value& value, std::vector<uint8_t>* const out) {
    bool b = false;
    int64_t i = 0;
    uint64_t u = 0;
    double d = 0.0;
    std::string s{};
    std::vector<uint8_t> bytes{};
    switch (value.type()) {
        case ValueType::Bool:
            (void)value.as_bool(&b);
            out->push_back(static_cast<uint8_t>((kMajorSimple << 5) | (b ? kSimpleTrue : kSimpleFalse)));
            return;
        case ValueType::Int64:
            (void)value.as_int64(&i);
            if (i >= 0) {
                append_type_and_length(kMajorUnsigned, static_cast<uint64_t>(i), out);
                return;
            }
            append_type_and_length(kMajorNegative, static_cast<uint64_t>(-(i + 1)), out);
            return;
        case ValueType::UInt64:
            (void)value.as_uint64(&u);
            append_type_and_length(kMajorUnsigned, u, out);
            return;
        case ValueType::Double:
            (void)value.as_double(&d);
            append_double(d, out);
            return;
        case ValueType::String:
            (void)value.as_string(&s);
            append_text_bytes(s, out);
            return;
        case ValueType::Bytes:
            (void)value.as_bytes(&bytes);
            append_bytes(bytes, out);
            return;
    }
}

bool decode_map_header(const std::vector<uint8_t>& bytes, size_t* const cursor, uint64_t* const map_size) {
    uint8_t head = 0u;
    if (!read_u8(bytes, cursor, &head)) {
        return false;
    }
    const uint8_t major = static_cast<uint8_t>(head >> 5);
    const uint8_t additional = static_cast<uint8_t>(head & 0x1Fu);
    if (major != kMajorMap) {
        return false;
    }
    if (!decode_additional_as_u64(bytes, cursor, additional, map_size)) {
        return false;
    }
    if (*map_size > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        return false;
    }
    return true;
}

}  // namespace

bool encode_string_map(const StringKeyValueMap& entries, std::vector<uint8_t>* const out_bytes) {
    if (out_bytes == nullptr) {
        return false;
    }
    out_bytes->clear();
    append_type_and_length(kMajorMap, static_cast<uint64_t>(entries.size()), out_bytes);
    for (const auto& [key, value] : entries) {
        append_text_bytes(key, out_bytes);
        append_scalar_value(value, out_bytes);
    }
    return true;
}

bool append_string_map_header(const size_t entry_count, std::vector<uint8_t>* const out_bytes) {
    if (out_bytes == nullptr) {
        return false;
    }
    append_type_and_length(kMajorMap, static_cast<uint64_t>(entry_count), out_bytes);
    return true;
}

bool append_text_string(const std::string_view value, std::vector<uint8_t>* const out_bytes) {
    if (out_bytes == nullptr) {
        return false;
    }
    append_text_bytes(value, out_bytes);
    return true;
}

bool append_value(const Value& value, std::vector<uint8_t>* const out_bytes) {
    if (out_bytes == nullptr) {
        return false;
    }
    append_scalar_value(value, out_bytes);
    return true;
}

bool decode_string_map(const std::vector<uint8_t>& bytes, StringKeyValueMap* const out_entries) {
    if (out_entries == nullptr) {
        return false;
    }
    out_entries->clear();

    size_t cursor = 0u;
    uint64_t map_size = 0u;
    if (!decode_map_header(bytes, &cursor, &map_size)) {
        return false;
    }

    for (size_t i = 0u; i < static_cast<size_t>(map_size); ++i) {
        std::string key{};
        if (!decode_text(bytes, &cursor, &key)) {
            return false;
        }
        Value value{};
        if (!decode_value(bytes, &cursor, &value)) {
            return false;
        }
        out_entries->emplace_back(std::move(key), std::move(value));
    }

    if (cursor != bytes.size()) {
        return false;
    }
    return true;
}

bool encode_unsigned_map_canonical(const UnsignedKeyValueMap& entries, std::vector<uint8_t>* const out_bytes) {
    if (out_bytes == nullptr) {
        return false;
    }
    out_bytes->clear();

    UnsignedKeyValueMap ordered = entries;
    std::sort(ordered.begin(), ordered.end(), [](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });

    append_type_and_length(kMajorMap, static_cast<uint64_t>(ordered.size()), out_bytes);
    for (const auto& [key, value] : ordered) {
        append_type_and_length(kMajorUnsigned, key, out_bytes);
        append_scalar_value(value, out_bytes);
    }
    return true;
}

bool decode_unsigned_map(const std::vector<uint8_t>& bytes, UnsignedKeyValueMap* const out_entries) {
    if (out_entries == nullptr) {
        return false;
    }
    out_entries->clear();

    size_t cursor = 0u;
    uint64_t map_size = 0u;
    if (!decode_map_header(bytes, &cursor, &map_size)) {
        return false;
    }

    for (size_t i = 0u; i < static_cast<size_t>(map_size); ++i) {
        uint64_t key = 0u;
        if (!decode_unsigned(bytes, &cursor, &key)) {
            return false;
        }
        Value value{};
        if (!decode_value(bytes, &cursor, &value)) {
            return false;
        }
        out_entries->emplace_back(key, std::move(value));
    }

    if (cursor != bytes.size()) {
        return false;
    }
    return true;
}

}  // namespace prf::cbor
