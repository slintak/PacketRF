#include "control/protocol/message_decoder.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

#include "control/limits.hpp"
#include "control/protocol/wire_format.hpp"

namespace prf::control::protocol {
namespace {

constexpr uint8_t kMajorUnsigned = 0u;
constexpr uint8_t kMajorNegative = 1u;
constexpr uint8_t kMajorBytes = 2u;
constexpr uint8_t kMajorText = 3u;
constexpr uint8_t kMajorMap = 5u;
constexpr uint8_t kMajorSimple = 7u;

constexpr uint8_t kSimpleFalse = 20u;
constexpr uint8_t kSimpleTrue = 21u;
constexpr uint8_t kSimpleFloat16 = 25u;
constexpr uint8_t kSimpleFloat32 = 26u;
constexpr uint8_t kSimpleFloat64 = 27u;

double decode_half_to_double(const uint16_t half) {
    const uint16_t sign = static_cast<uint16_t>((half >> 15) & 0x1u);
    const uint16_t exponent = static_cast<uint16_t>((half >> 10) & 0x1Fu);
    const uint16_t fraction = static_cast<uint16_t>(half & 0x03FFu);

    double value = 0.0;
    if (exponent == 0u) {
        if (fraction == 0u) {
            value = 0.0;
        } else {
            // Subnormal half: (fraction / 2^10) * 2^-14 == fraction * 2^-24.
            value = std::ldexp(static_cast<double>(fraction), -24);
        }
    } else if (exponent == 0x1Fu) {
        value = (fraction == 0u) ? std::numeric_limits<double>::infinity() : std::numeric_limits<double>::quiet_NaN();
    } else {
        const double mantissa = 1.0 + (static_cast<double>(fraction) / 1024.0);
        value = std::ldexp(mantissa, static_cast<int>(exponent) - 15);
    }
    return (sign != 0u) ? -value : value;
}

bool read_u8(std::span<const uint8_t> bytes, size_t* const cursor, uint8_t* const out_value) {
    if (cursor == nullptr || out_value == nullptr || *cursor >= bytes.size()) {
        return false;
    }
    *out_value = bytes[*cursor];
    *cursor += 1u;
    return true;
}

bool read_exact(std::span<const uint8_t> bytes, size_t* const cursor, uint8_t* const out, const size_t size) {
    if (cursor == nullptr || out == nullptr) {
        return false;
    }
    if (*cursor > bytes.size() || (bytes.size() - *cursor) < size) {
        return false;
    }
    std::memcpy(out, bytes.data() + *cursor, size);
    *cursor += size;
    return true;
}

bool decode_additional_as_u64(
    std::span<const uint8_t> bytes,
    size_t* const cursor,
    const uint8_t additional,
    uint64_t* const out_value
) {
    if (cursor == nullptr || out_value == nullptr) {
        return false;
    }
    if (additional <= 23u) {
        *out_value = additional;
        return true;
    }
    if (additional == 24u) {
        uint8_t value = 0u;
        if (!read_u8(bytes, cursor, &value)) {
            return false;
        }
        *out_value = value;
        return true;
    }
    if (additional == 25u) {
        uint8_t raw[2]{};
        if (!read_exact(bytes, cursor, raw, sizeof(raw))) {
            return false;
        }
        *out_value = static_cast<uint64_t>((static_cast<uint16_t>(raw[0]) << 8) | static_cast<uint16_t>(raw[1]));
        return true;
    }
    if (additional == 26u) {
        uint8_t raw[4]{};
        if (!read_exact(bytes, cursor, raw, sizeof(raw))) {
            return false;
        }
        *out_value = (static_cast<uint64_t>(raw[0]) << 24) | (static_cast<uint64_t>(raw[1]) << 16) |
                     (static_cast<uint64_t>(raw[2]) << 8) | static_cast<uint64_t>(raw[3]);
        return true;
    }
    if (additional == 27u) {
        uint8_t raw[8]{};
        if (!read_exact(bytes, cursor, raw, sizeof(raw))) {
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

bool decode_text_view(
    std::span<const uint8_t> bytes,
    size_t* const cursor,
    std::string_view* const out_value,
    const size_t max_bytes
) {
    if (cursor == nullptr || out_value == nullptr || *cursor >= bytes.size()) {
        return false;
    }
    const uint8_t head = bytes[*cursor];
    *cursor += 1u;
    const uint8_t major = static_cast<uint8_t>(head >> 5);
    const uint8_t additional = static_cast<uint8_t>(head & 0x1Fu);
    if (major != kMajorText) {
        return false;
    }

    uint64_t size = 0u;
    if (!decode_additional_as_u64(bytes, cursor, additional, &size)) {
        return false;
    }
    if (size > static_cast<uint64_t>(max_bytes) || size > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        return false;
    }
    const size_t size_sz = static_cast<size_t>(size);
    if (*cursor > bytes.size() || (bytes.size() - *cursor) < size_sz) {
        return false;
    }

    *out_value = std::string_view(reinterpret_cast<const char*>(bytes.data() + *cursor), size_sz);
    *cursor += size_sz;
    return true;
}

bool decode_map_header(std::span<const uint8_t> bytes, size_t* const cursor, uint64_t* const out_map_size) {
    uint8_t head = 0u;
    if (!read_u8(bytes, cursor, &head)) {
        return false;
    }
    const uint8_t major = static_cast<uint8_t>(head >> 5);
    const uint8_t additional = static_cast<uint8_t>(head & 0x1Fu);
    if (major != kMajorMap) {
        return false;
    }
    if (!decode_additional_as_u64(bytes, cursor, additional, out_map_size)) {
        return false;
    }
    if (*out_map_size > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        return false;
    }
    return true;
}

bool decode_scalar_value(
    std::span<const uint8_t> bytes,
    size_t* const cursor,
    prf::control::RequestValueView* const out_value
) {
    if (cursor == nullptr || out_value == nullptr || *cursor >= bytes.size()) {
        return false;
    }

    const uint8_t head = bytes[*cursor];
    *cursor += 1u;
    const uint8_t major = static_cast<uint8_t>(head >> 5);
    const uint8_t additional = static_cast<uint8_t>(head & 0x1Fu);

    if (major == kMajorUnsigned) {
        uint64_t value = 0u;
        if (!decode_additional_as_u64(bytes, cursor, additional, &value)) {
            return false;
        }
        *out_value = prf::control::RequestValueView{
            .type = prf::control::RequestValueType::UInt64,
            .uint64_value = value,
        };
        return true;
    }

    if (major == kMajorNegative) {
        uint64_t encoded = 0u;
        if (!decode_additional_as_u64(bytes, cursor, additional, &encoded)) {
            return false;
        }
        const uint64_t max_encoded = static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 1u;
        if (encoded > max_encoded) {
            return false;
        }
        const int64_t value = (encoded == max_encoded)
                                  ? std::numeric_limits<int64_t>::min()
                                  : static_cast<int64_t>(-1 - static_cast<int64_t>(encoded));
        *out_value = prf::control::RequestValueView{
            .type = prf::control::RequestValueType::Int64,
            .int64_value = value,
        };
        return true;
    }

    if (major == kMajorBytes) {
        uint64_t size = 0u;
        if (!decode_additional_as_u64(bytes, cursor, additional, &size) ||
            size > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
            return false;
        }
        const size_t size_sz = static_cast<size_t>(size);
        if (*cursor > bytes.size() || (bytes.size() - *cursor) < size_sz) {
            return false;
        }
        *out_value = prf::control::RequestValueView{
            .type = prf::control::RequestValueType::Bytes,
            .bytes_value = bytes.subspan(*cursor, size_sz),
        };
        *cursor += size_sz;
        return true;
    }

    if (major == kMajorText) {
        uint64_t size = 0u;
        if (!decode_additional_as_u64(bytes, cursor, additional, &size) ||
            size > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
            return false;
        }
        const size_t size_sz = static_cast<size_t>(size);
        if (*cursor > bytes.size() || (bytes.size() - *cursor) < size_sz) {
            return false;
        }
        *out_value = prf::control::RequestValueView{
            .type = prf::control::RequestValueType::String,
            .string_value = std::string_view(reinterpret_cast<const char*>(bytes.data() + *cursor), size_sz),
        };
        *cursor += size_sz;
        return true;
    }

    if (major == kMajorSimple) {
        if (additional == kSimpleFalse || additional == kSimpleTrue) {
            *out_value = prf::control::RequestValueView{
                .type = prf::control::RequestValueType::Bool,
                .bool_value = (additional == kSimpleTrue),
            };
            return true;
        }
        if (additional == kSimpleFloat16) {
            uint8_t raw[2]{};
            if (!read_exact(bytes, cursor, raw, sizeof(raw))) {
                return false;
            }
            const uint16_t bits = static_cast<uint16_t>((static_cast<uint16_t>(raw[0]) << 8) | raw[1]);
            *out_value = prf::control::RequestValueView{
                .type = prf::control::RequestValueType::Double,
                .double_value = decode_half_to_double(bits),
            };
            return true;
        }
        if (additional == kSimpleFloat32) {
            uint8_t raw[4]{};
            if (!read_exact(bytes, cursor, raw, sizeof(raw))) {
                return false;
            }
            const uint32_t bits = (static_cast<uint32_t>(raw[0]) << 24) | (static_cast<uint32_t>(raw[1]) << 16) |
                                  (static_cast<uint32_t>(raw[2]) << 8) | static_cast<uint32_t>(raw[3]);
            float value = 0.0f;
            std::memcpy(&value, &bits, sizeof(value));
            *out_value = prf::control::RequestValueView{
                .type = prf::control::RequestValueType::Double,
                .double_value = static_cast<double>(value),
            };
            return true;
        }
        if (additional == kSimpleFloat64) {
            uint8_t raw[8]{};
            if (!read_exact(bytes, cursor, raw, sizeof(raw))) {
                return false;
            }
            const uint64_t bits = (static_cast<uint64_t>(raw[0]) << 56) | (static_cast<uint64_t>(raw[1]) << 48) |
                                  (static_cast<uint64_t>(raw[2]) << 40) | (static_cast<uint64_t>(raw[3]) << 32) |
                                  (static_cast<uint64_t>(raw[4]) << 24) | (static_cast<uint64_t>(raw[5]) << 16) |
                                  (static_cast<uint64_t>(raw[6]) << 8) | static_cast<uint64_t>(raw[7]);
            double value = 0.0;
            std::memcpy(&value, &bits, sizeof(value));
            *out_value = prf::control::RequestValueView{
                .type = prf::control::RequestValueType::Double,
                .double_value = value,
            };
            return true;
        }
    }

    return false;
}

bool has_duplicate_key(const std::span<prf::control::RequestArgView> decoded_args, const size_t arg_count, const std::string_view key) {
    for (size_t i = 0; i < arg_count; ++i) {
        if (decoded_args[i].key == key) {
            return true;
        }
    }
    return false;
}

bool decode_unsigned(std::span<const uint8_t> bytes, size_t* const cursor, uint64_t* const out_value) {
    if (cursor == nullptr || out_value == nullptr || *cursor >= bytes.size()) {
        return false;
    }
    const uint8_t head = bytes[*cursor];
    *cursor += 1u;
    const uint8_t major = static_cast<uint8_t>(head >> 5);
    const uint8_t additional = static_cast<uint8_t>(head & 0x1Fu);
    if (major != kMajorUnsigned) {
        return false;
    }
    return decode_additional_as_u64(bytes, cursor, additional, out_value);
}

bool decode_args_map(
    std::span<const uint8_t> payload,
    size_t* const cursor,
    const std::span<prf::control::RequestArgView> arg_storage,
    size_t* const out_arg_count
) {
    if (cursor == nullptr || out_arg_count == nullptr) {
        return false;
    }
    *out_arg_count = 0u;

    uint64_t map_size = 0u;
    if (!decode_map_header(payload, cursor, &map_size)) {
        return false;
    }
    if (map_size > static_cast<uint64_t>(prf::control::kControlMaxRequestFields)) {
        return false;
    }

    for (size_t i = 0; i < static_cast<size_t>(map_size); ++i) {
        if (*out_arg_count >= arg_storage.size() || *out_arg_count >= prf::control::kControlMaxRequestFields) {
            return false;
        }

        std::string_view key{};
        if (!decode_text_view(payload, cursor, &key, prf::control::kControlMaxKeyBytes) ||
            has_duplicate_key(arg_storage, *out_arg_count, key)) {
            return false;
        }

        arg_storage[*out_arg_count].key = key;
        if (!decode_scalar_value(payload, cursor, &arg_storage[*out_arg_count].value)) {
            return false;
        }
        *out_arg_count += 1u;
    }
    return true;
}

}  // namespace

bool decode_request_payload(
    const std::span<const uint8_t> payload,
    const std::span<prf::control::RequestArgView> arg_storage,
    std::string_view* const out_path,
    size_t* const out_arg_count
) {
    if (out_path == nullptr || out_arg_count == nullptr || payload.empty()) {
        return false;
    }

    *out_path = {};
    *out_arg_count = 0u;

    size_t cursor = 0u;
    uint64_t top_map_size = 0u;
    if (!decode_map_header(payload, &cursor, &top_map_size)) {
        return false;
    }
    if (top_map_size == 0u || top_map_size > 2u) {
        return false;
    }

    bool seen_path = false;
    bool seen_args = false;
    for (size_t i = 0; i < static_cast<size_t>(top_map_size); ++i) {
        uint64_t key = 0u;
        if (!decode_unsigned(payload, &cursor, &key) || key > static_cast<uint64_t>(std::numeric_limits<uint8_t>::max())) {
            return false;
        }

        if (key == static_cast<uint64_t>(prf::control::protocol::wire::RequestKey::Path)) {
            if (seen_path) {
                return false;
            }
            seen_path = true;
            if (!decode_text_view(payload, &cursor, out_path, prf::control::kControlMaxPathBytes) || out_path->empty()) {
                return false;
            }
            continue;
        }

        if (key == static_cast<uint64_t>(prf::control::protocol::wire::RequestKey::Args)) {
            if (seen_args) {
                return false;
            }
            seen_args = true;
            if (!decode_args_map(payload, &cursor, arg_storage, out_arg_count)) {
                return false;
            }
            continue;
        }

        // Unknown top-level keys are invalid in the new envelope.
        return false;
    }

    if (!seen_path || *out_arg_count > prf::control::kControlMaxRequestFields) {
        return false;
    }

    if (*out_arg_count > arg_storage.size()) {
            return false;
    }

    return cursor == payload.size();
}

}  // namespace prf::control::protocol
