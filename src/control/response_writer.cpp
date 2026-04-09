#include "control/response_writer.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstring>
#include <cstdio>

#include "control/limits.hpp"

namespace prf::control {
namespace {

constexpr uint8_t kMajorUnsigned = 0u;
constexpr uint8_t kMajorNegative = 1u;
constexpr uint8_t kMajorBytes = 2u;
constexpr uint8_t kMajorText = 3u;
constexpr uint8_t kMajorMap = 5u;
constexpr uint8_t kMajorSimple = 7u;
constexpr uint8_t kSimpleFalse = 20u;
constexpr uint8_t kSimpleTrue = 21u;
constexpr uint8_t kSimpleFloat64 = 27u;

}  // namespace

ResponseWriter::ResponseWriter(const std::span<uint8_t> buffer) {
    reset(buffer);
}

void ResponseWriter::reset(const std::span<uint8_t> buffer) {
    const size_t capped_size = std::min(buffer.size(), kControlMaxWireBytes);
    buffer_ = buffer.first(capped_size);
    used_bytes_ = kHeaderReserveBytes;
    payload_offset_ = 0u;
    field_count_ = 0u;
    payload_dirty_ = true;
    overflowed_ = false;
    error_code_ = nullptr;
    has_error_code_enum_ = false;
    wire_mode_ = false;

    if (buffer_.size() < kHeaderReserveBytes) {
        mark_overflow();
        return;
    }

    rebuild_success_prefix();
}

bool ResponseWriter::add_bool(const std::string_view key, const bool value) {
    return add_bool_internal(key, value);
}

bool ResponseWriter::add_i64(const std::string_view key, const int64_t value) {
    return add_i64_internal(key, value);
}

bool ResponseWriter::add_u64(const std::string_view key, const uint64_t value) {
    return add_u64_internal(key, value);
}

bool ResponseWriter::add_double(const std::string_view key, const double value) {
    return add_double_internal(key, value);
}

bool ResponseWriter::add_text(const std::string_view key, const std::string_view value) {
    return add_text_internal(key, value);
}

bool ResponseWriter::add_bytes(const std::string_view key, const std::span<const uint8_t> value) {
    return add_bytes_internal(key, value);
}

bool ResponseWriter::add_ipv4_text(const std::string_view key, const uint32_t ip) {
    std::array<char, 16> text{};
    const int written = std::snprintf(
        text.data(),
        text.size(),
        "%u.%u.%u.%u",
        static_cast<unsigned>((ip >> 24) & 0xFFu),
        static_cast<unsigned>((ip >> 16) & 0xFFu),
        static_cast<unsigned>((ip >> 8) & 0xFFu),
        static_cast<unsigned>(ip & 0xFFu)
    );
    if (written <= 0 || static_cast<size_t>(written) >= text.size()) {
        mark_overflow();
        return false;
    }
    return add_text(key, std::string_view(text.data(), static_cast<size_t>(written)));
}

bool ResponseWriter::add_hex_text(const std::string_view key, const std::span<const uint8_t> bytes) {
    constexpr char kHexDigits[] = "0123456789abcdef";
    if (error_code_ != nullptr || overflowed_) {
        return false;
    }
    const size_t saved_used = used_bytes_;
    const size_t saved_count = field_count_;
    if (!append_text(key) || !append_type_and_length(kMajorText, bytes.size() * 2u)) {
        used_bytes_ = saved_used;
        field_count_ = saved_count;
        mark_overflow();
        return false;
    }
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (!append_byte(static_cast<uint8_t>(kHexDigits[(bytes[i] >> 4) & 0x0Fu])) ||
            !append_byte(static_cast<uint8_t>(kHexDigits[bytes[i] & 0x0Fu]))) {
            used_bytes_ = saved_used;
            field_count_ = saved_count;
            mark_overflow();
            return false;
        }
    }
    ++field_count_;
    payload_dirty_ = true;
    return true;
}

void ResponseWriter::set_error(const ErrorCode code) {
    error_code_ = to_string(code);
    error_code_enum_ = code;
    has_error_code_enum_ = true;
    payload_dirty_ = true;
}

void ResponseWriter::set_error(const char* const code) {
    error_code_ = code;
    has_error_code_enum_ = false;
    payload_dirty_ = true;
}

bool ResponseWriter::error_code_enum(ErrorCode* const out_code) const {
    if (out_code == nullptr || !has_error_code_enum_) {
        return false;
    }
    *out_code = error_code_enum_;
    return true;
}

std::span<const uint8_t> ResponseWriter::payload() const {
    if (wire_mode_) {
        if (overflowed_) {
            return {};
        }
        return std::span<const uint8_t>(buffer_.data(), used_bytes_);
    }
    return ensure_payload_current() ? std::span<const uint8_t>(buffer_.data() + payload_offset_, used_bytes_ - payload_offset_)
                                    : std::span<const uint8_t>{};
}

bool ResponseWriter::wire_reset() {
    if (buffer_.empty()) {
        mark_overflow();
        return false;
    }
    used_bytes_ = 0u;
    payload_offset_ = 0u;
    field_count_ = 0u;
    payload_dirty_ = false;
    overflowed_ = false;
    error_code_ = nullptr;
    has_error_code_enum_ = false;
    wire_mode_ = true;
    return true;
}

bool ResponseWriter::wire_start_map(const size_t pair_count) {
    return wire_reset() && wire_begin_map(pair_count);
}

bool ResponseWriter::wire_begin_map(const size_t pair_count) {
    if (!wire_mode_ || overflowed_) {
        return false;
    }
    if (!append_type_and_length(kMajorMap, pair_count)) {
        mark_overflow();
        return false;
    }
    return true;
}

bool ResponseWriter::wire_begin_array(const size_t item_count) {
    if (!wire_mode_ || overflowed_) {
        return false;
    }
    if (item_count > kControlMaxCollectionCount) {
        mark_overflow();
        return false;
    }
    if (!append_type_and_length(4u, item_count)) {
        mark_overflow();
        return false;
    }
    return true;
}

bool ResponseWriter::wire_add_key_u64(const uint64_t key) {
    return wire_add_u64(key);
}

bool ResponseWriter::wire_add_key_text(const std::string_view key) {
    if (key.empty() || key.size() > kControlMaxKeyBytes) {
        mark_overflow();
        return false;
    }
    return wire_add_text(key);
}

bool ResponseWriter::wire_add_bool(const bool value) {
    return wire_append(append_bool_value(value));
}

bool ResponseWriter::wire_add_i64(const int64_t value) {
    return wire_append(append_i64_value(value));
}

bool ResponseWriter::wire_add_u64(const uint64_t value) {
    return wire_append(append_u64_value(value));
}

bool ResponseWriter::wire_add_double(const double value) {
    return wire_append(append_double_value(value));
}

bool ResponseWriter::wire_add_text(const std::string_view value) {
    return wire_append(append_text(value));
}

bool ResponseWriter::wire_add_bytes(const std::span<const uint8_t> value) {
    return wire_append(append_bytes(value));
}

bool ResponseWriter::wire_add_preencoded(const std::span<const uint8_t> encoded_item) {
    return wire_append(append_raw(encoded_item));
}

bool ResponseWriter::wire_begin_ok_response(
    const protocol::wire::Kind kind,
    const std::string_view path,
    const size_t payload_pairs
) {
    if (path.empty() || path.size() > kControlMaxPathBytes) {
        mark_overflow();
        return false;
    }
    if (!wire_start_map(3u + payload_pairs) ||
        !wire_add_key_u64(static_cast<uint64_t>(protocol::wire::ResponseKey::Status)) ||
        !wire_add_u64(static_cast<uint64_t>(protocol::wire::Status::Ok)) ||
        !wire_add_key_u64(static_cast<uint64_t>(protocol::wire::ResponseKey::Kind)) ||
        !wire_add_u64(static_cast<uint64_t>(kind)) ||
        !wire_add_key_u64(static_cast<uint64_t>(protocol::wire::ResponseKey::Path)) ||
        !wire_add_text(path)) {
        mark_overflow();
        return false;
    }
    return true;
}

bool ResponseWriter::wire_begin_error_response(
    const std::string_view path,
    const uint64_t error_code,
    const std::string_view error_detail
) {
    if (path.size() > kControlMaxPathBytes) {
        mark_overflow();
        return false;
    }
    const size_t pair_count = error_detail.empty() ? 3u : 4u;
    if (!wire_start_map(pair_count) ||
        !wire_add_key_u64(static_cast<uint64_t>(protocol::wire::ResponseKey::Status)) ||
        !wire_add_u64(static_cast<uint64_t>(protocol::wire::Status::Error)) ||
        !wire_add_key_u64(static_cast<uint64_t>(protocol::wire::ResponseKey::Path)) ||
        !wire_add_text(path) ||
        !wire_add_key_u64(static_cast<uint64_t>(protocol::wire::ResponseKey::ErrorCode)) ||
        !wire_add_u64(error_code)) {
        mark_overflow();
        return false;
    }
    if (!error_detail.empty()) {
        if (!wire_add_key_u64(static_cast<uint64_t>(protocol::wire::ResponseKey::ErrorDetail)) ||
            !wire_add_text(error_detail)) {
            mark_overflow();
            return false;
        }
    }
    return true;
}

bool ResponseWriter::add_bool_internal(const std::string_view key, const bool value) const {
    return add_keyed_value_internal(key, [this, value]() { return append_bool_value(value); });
}

bool ResponseWriter::add_i64_internal(const std::string_view key, const int64_t value) const {
    return add_keyed_value_internal(key, [this, value]() { return append_i64_value(value); });
}

bool ResponseWriter::add_u64_internal(const std::string_view key, const uint64_t value) const {
    return add_keyed_value_internal(key, [this, value]() { return append_u64_value(value); });
}

bool ResponseWriter::add_double_internal(const std::string_view key, const double value) const {
    return add_keyed_value_internal(key, [this, value]() { return append_double_value(value); });
}

bool ResponseWriter::add_text_internal(const std::string_view key, const std::string_view value) const {
    return add_keyed_value_internal(key, [this, value]() { return append_text(value); });
}

bool ResponseWriter::add_bytes_internal(const std::string_view key, const std::span<const uint8_t> value) const {
    return add_keyed_value_internal(key, [this, value]() { return append_bytes(value); });
}

bool ResponseWriter::ensure_payload_current() const {
    if (overflowed_ || buffer_.size() < kHeaderReserveBytes) {
        return false;
    }
    if (!payload_dirty_) {
        return true;
    }

    if (error_code_ != nullptr) {
        clear_body();
        const char* const code = error_code_;
        error_code_ = nullptr;
        if (!add_text_internal("status", "error") || !add_text_internal("error", code != nullptr ? code : "error")) {
            error_code_ = code;
            return false;
        }
        error_code_ = code;
    }

    std::array<uint8_t, kHeaderReserveBytes> header{};
    size_t header_size = 0u;
    if (field_count_ <= 23u) {
        header[0] = static_cast<uint8_t>((kMajorMap << 5) | static_cast<uint8_t>(field_count_));
        header_size = 1u;
    } else if (field_count_ <= 0xFFu) {
        header[0] = static_cast<uint8_t>((kMajorMap << 5) | 24u);
        header[1] = static_cast<uint8_t>(field_count_);
        header_size = 2u;
    } else if (field_count_ <= 0xFFFFu) {
        header[0] = static_cast<uint8_t>((kMajorMap << 5) | 25u);
        header[1] = static_cast<uint8_t>((field_count_ >> 8) & 0xFFu);
        header[2] = static_cast<uint8_t>(field_count_ & 0xFFu);
        header_size = 3u;
    } else {
        mark_overflow();
        return false;
    }

    payload_offset_ = kHeaderReserveBytes - header_size;
    std::copy(header.begin(), header.begin() + static_cast<std::ptrdiff_t>(header_size), buffer_.begin() + static_cast<std::ptrdiff_t>(payload_offset_));
    payload_dirty_ = false;
    return true;
}

void ResponseWriter::rebuild_success_prefix() const {
    clear_body();
    error_code_ = nullptr;
    has_error_code_enum_ = false;
    if (!add_text_internal("status", "ok")) {
        mark_overflow();
    }
}

void ResponseWriter::clear_body() const {
    used_bytes_ = kHeaderReserveBytes;
    payload_offset_ = 0u;
    field_count_ = 0u;
    payload_dirty_ = true;
}

void ResponseWriter::mark_overflow() const {
    overflowed_ = true;
    payload_offset_ = 0u;
    used_bytes_ = 0u;
    payload_dirty_ = false;
}

bool ResponseWriter::append_text(const std::string_view value) const {
    return append_type_and_length(kMajorText, value.size()) &&
        append_raw(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(value.data()), value.size()));
}

bool ResponseWriter::append_bytes(const std::span<const uint8_t> value) const {
    return append_type_and_length(kMajorBytes, value.size()) && append_raw(value);
}

bool ResponseWriter::append_bool_value(const bool value) const {
    return append_byte(static_cast<uint8_t>((kMajorSimple << 5) | (value ? kSimpleTrue : kSimpleFalse)));
}

bool ResponseWriter::append_i64_value(const int64_t value) const {
    if (value >= 0) {
        return append_u64_value(static_cast<uint64_t>(value));
    }
    const uint64_t encoded = static_cast<uint64_t>(-1 - value);
    return append_type_and_length(kMajorNegative, encoded);
}

bool ResponseWriter::append_u64_value(const uint64_t value) const {
    return append_type_and_length(kMajorUnsigned, value);
}

bool ResponseWriter::append_double_value(const double value) const {
    if (!append_byte(static_cast<uint8_t>((kMajorSimple << 5) | kSimpleFloat64))) {
        return false;
    }
    const uint64_t bits = std::bit_cast<uint64_t>(value);
    const std::array<uint8_t, 8> raw{
        static_cast<uint8_t>((bits >> 56) & 0xFFu),
        static_cast<uint8_t>((bits >> 48) & 0xFFu),
        static_cast<uint8_t>((bits >> 40) & 0xFFu),
        static_cast<uint8_t>((bits >> 32) & 0xFFu),
        static_cast<uint8_t>((bits >> 24) & 0xFFu),
        static_cast<uint8_t>((bits >> 16) & 0xFFu),
        static_cast<uint8_t>((bits >> 8) & 0xFFu),
        static_cast<uint8_t>(bits & 0xFFu),
    };
    return append_raw(raw);
}

bool ResponseWriter::append_type_and_length(const uint8_t major, const uint64_t value) const {
    if (value <= 23u) {
        return append_byte(static_cast<uint8_t>((major << 5) | static_cast<uint8_t>(value)));
    }
    if (value <= 0xFFu) {
        return append_byte(static_cast<uint8_t>((major << 5) | 24u)) &&
            append_byte(static_cast<uint8_t>(value));
    }
    if (value <= 0xFFFFu) {
        return append_byte(static_cast<uint8_t>((major << 5) | 25u)) &&
            append_byte(static_cast<uint8_t>((value >> 8) & 0xFFu)) &&
            append_byte(static_cast<uint8_t>(value & 0xFFu));
    }
    if (value <= 0xFFFFFFFFu) {
        return append_byte(static_cast<uint8_t>((major << 5) | 26u)) &&
            append_byte(static_cast<uint8_t>((value >> 24) & 0xFFu)) &&
            append_byte(static_cast<uint8_t>((value >> 16) & 0xFFu)) &&
            append_byte(static_cast<uint8_t>((value >> 8) & 0xFFu)) &&
            append_byte(static_cast<uint8_t>(value & 0xFFu));
    }
    return append_byte(static_cast<uint8_t>((major << 5) | 27u)) &&
        append_byte(static_cast<uint8_t>((value >> 56) & 0xFFu)) &&
        append_byte(static_cast<uint8_t>((value >> 48) & 0xFFu)) &&
        append_byte(static_cast<uint8_t>((value >> 40) & 0xFFu)) &&
        append_byte(static_cast<uint8_t>((value >> 32) & 0xFFu)) &&
        append_byte(static_cast<uint8_t>((value >> 24) & 0xFFu)) &&
        append_byte(static_cast<uint8_t>((value >> 16) & 0xFFu)) &&
        append_byte(static_cast<uint8_t>((value >> 8) & 0xFFu)) &&
        append_byte(static_cast<uint8_t>(value & 0xFFu));
}

bool ResponseWriter::append_byte(const uint8_t value) const {
    if (used_bytes_ >= buffer_.size()) {
        return false;
    }
    buffer_[used_bytes_++] = value;
    return true;
}

bool ResponseWriter::append_raw(const std::span<const uint8_t> bytes) const {
    if (used_bytes_ > buffer_.size() || bytes.size() > (buffer_.size() - used_bytes_)) {
        return false;
    }
    std::memmove(
        buffer_.data() + static_cast<std::ptrdiff_t>(used_bytes_),
        bytes.data(),
        bytes.size()
    );
    used_bytes_ += bytes.size();
    return true;
}

bool ResponseWriter::wire_append(const bool append_ok) const {
    if (!wire_mode_ || overflowed_ || !append_ok) {
        mark_overflow();
        return false;
    }
    return true;
}

bool format_indexed_key(
    const std::span<char> buffer,
    const std::string_view prefix,
    const size_t index,
    const std::string_view suffix,
    std::string_view* const out_key
) {
    if (out_key == nullptr || buffer.empty() || prefix.size() + suffix.size() + 1u >= buffer.size()) {
        return false;
    }

    char* cursor = buffer.data();
    std::copy(prefix.begin(), prefix.end(), cursor);
    cursor += prefix.size();
    const auto [ptr, ec] = std::to_chars(cursor, buffer.data() + buffer.size(), index);
    if (ec != std::errc{}) {
        return false;
    }
    cursor = ptr;
    if (static_cast<size_t>(cursor - buffer.data()) + suffix.size() >= buffer.size()) {
        return false;
    }
    std::copy(suffix.begin(), suffix.end(), cursor);
    cursor += suffix.size();
    *out_key = std::string_view(buffer.data(), static_cast<size_t>(cursor - buffer.data()));
    return true;
}

}  // namespace prf::control
