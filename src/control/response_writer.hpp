#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "control/errors.hpp"
#include "control/limits.hpp"
#include "control/protocol/wire_format.hpp"

namespace prf::control {

/// Streaming CBOR map writer for control responses.
///
/// Writer appends key/value pairs directly into caller-owned output buffer and
/// never owns payload memory. On overflow, writer enters sticky error state and
/// further appends fail.
class ResponseWriter final {
public:
    ResponseWriter() = default;
    /// Initializes writer over caller-owned output buffer.
    explicit ResponseWriter(std::span<uint8_t> buffer);

    /// Rebinds writer to a new output buffer and clears previous state.
    void reset(std::span<uint8_t> buffer);

    /// Appends `key: bool`.
    bool add_bool(std::string_view key, bool value);
    /// Appends `key: int64`.
    bool add_i64(std::string_view key, int64_t value);
    /// Appends `key: uint64`.
    bool add_u64(std::string_view key, uint64_t value);
    /// Appends `key: double`.
    bool add_double(std::string_view key, double value);
    /// Appends `key: text`.
    bool add_text(std::string_view key, std::string_view value);
    /// Appends `key: bytes`.
    bool add_bytes(std::string_view key, std::span<const uint8_t> value);
    /// Appends `key: "a.b.c.d"` from IPv4 uint32.
    bool add_ipv4_text(std::string_view key, uint32_t ip);
    /// Appends `key: "<hex>"` where bytes are encoded as lowercase hex text.
    bool add_hex_text(std::string_view key, std::span<const uint8_t> bytes);

    /// Switches payload to error envelope from enum code.
    void set_error(ErrorCode code);
    /// Switches payload to error envelope from preformatted string code.
    void set_error(const char* code);

    /// Returns true when writer is still in success mode.
    bool ok() const { return error_code_ == nullptr; }
    /// Returns current string error code token, or null in success mode.
    const char* error_code() const { return error_code_; }
    /// Returns enum error code when set via `set_error(ErrorCode)`.
    bool error_code_enum(ErrorCode* out_code) const;
    /// Returns true when buffer capacity has been exceeded.
    bool overflowed() const { return overflowed_; }
    /// Number of appended fields in current envelope.
    size_t field_count() const { return field_count_; }
    /// Returns encoded payload view in caller buffer.
    std::span<const uint8_t> payload() const;

    /// Resets writer to low-level wire mode without legacy auto-envelopes.
    bool wire_reset();
    /// Starts a new top-level map with fixed number of key/value pairs.
    bool wire_start_map(size_t pair_count);
    /// Appends one map header as value.
    bool wire_begin_map(size_t pair_count);
    /// Appends one array header as value.
    bool wire_begin_array(size_t item_count);
    /// Appends unsigned integer map key.
    bool wire_add_key_u64(uint64_t key);
    /// Appends text map key.
    bool wire_add_key_text(std::string_view key);
    /// Appends scalar/byte/text values in wire mode.
    bool wire_add_bool(bool value);
    bool wire_add_i64(int64_t value);
    bool wire_add_u64(uint64_t value);
    bool wire_add_double(double value);
    bool wire_add_text(std::string_view value);
    bool wire_add_bytes(std::span<const uint8_t> value);
    /// Appends already-encoded CBOR item in wire mode.
    bool wire_add_preencoded(std::span<const uint8_t> encoded_item);
    /// Starts canonical ok envelope map with fixed payload pair count.
    bool wire_begin_ok_response(protocol::wire::Kind kind, std::string_view path, size_t payload_pairs);
    /// Starts canonical error envelope map.
    bool wire_begin_error_response(std::string_view path, uint64_t error_code, std::string_view error_detail = {});

private:
    static constexpr size_t kHeaderReserveBytes = 3u;
    template <typename AppendFn>
    bool add_keyed_value_internal(std::string_view key, AppendFn&& append_value) const {
        if (error_code_ != nullptr || overflowed_ || key.empty() || key.size() > kControlMaxKeyBytes) {
            return false;
        }
        const size_t saved_used = used_bytes_;
        const size_t saved_count = field_count_;
        if (!append_text(key) || !append_value()) {
            used_bytes_ = saved_used;
            field_count_ = saved_count;
            mark_overflow();
            return false;
        }
        ++field_count_;
        payload_dirty_ = true;
        return true;
    }

    bool add_bool_internal(std::string_view key, bool value) const;
    bool add_i64_internal(std::string_view key, int64_t value) const;
    bool add_u64_internal(std::string_view key, uint64_t value) const;
    bool add_double_internal(std::string_view key, double value) const;
    bool add_text_internal(std::string_view key, std::string_view value) const;
    bool add_bytes_internal(std::string_view key, std::span<const uint8_t> value) const;
    bool ensure_payload_current() const;
    void rebuild_success_prefix() const;
    void clear_body() const;
    void mark_overflow() const;

    bool append_text(std::string_view value) const;
    bool append_bytes(std::span<const uint8_t> value) const;
    bool append_bool_value(bool value) const;
    bool append_i64_value(int64_t value) const;
    bool append_u64_value(uint64_t value) const;
    bool append_double_value(double value) const;
    bool append_type_and_length(uint8_t major, uint64_t value) const;
    bool append_byte(uint8_t value) const;
    bool append_raw(std::span<const uint8_t> bytes) const;
    bool wire_append(bool append_ok) const;

    mutable std::span<uint8_t> buffer_{};
    mutable size_t used_bytes_ = 0u;
    mutable size_t payload_offset_ = 0u;
    mutable size_t field_count_ = 0u;
    mutable bool payload_dirty_ = false;
    mutable bool overflowed_ = false;
    mutable const char* error_code_ = nullptr;
    mutable ErrorCode error_code_enum_ = ErrorCode::ServiceUnavailable;
    mutable bool has_error_code_enum_ = false;
    mutable bool wire_mode_ = false;
};

/// Formats `prefix + index + suffix` into caller scratch buffer.
///
/// Returns false when output does not fit.
bool format_indexed_key(
    std::span<char> buffer,
    std::string_view prefix,
    size_t index,
    std::string_view suffix,
    std::string_view* out_key
);

}  // namespace prf::control
