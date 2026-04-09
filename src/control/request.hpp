#pragma once

#include <cstdint>
#include <span>
#include <string_view>

/// Borrowed management request model produced by control request decoder.
namespace prf::control {

/// Scalar types accepted by control request argument parser.
enum class RequestValueType : uint8_t {
    Bool = 0,
    Int64 = 1,
    UInt64 = 2,
    Double = 3,
    String = 4,
    Bytes = 5,
};

/// Borrowed view of one decoded scalar request value.
///
/// String/bytes variants point into request payload storage.
struct RequestValueView final {
    RequestValueType type = RequestValueType::Bool;
    bool bool_value = false;
    int64_t int64_value = 0;
    uint64_t uint64_value = 0;
    double double_value = 0.0;
    std::string_view string_value{};
    std::span<const uint8_t> bytes_value{};

    /// Reads value as bool when type matches.
    bool as_bool(bool* out) const {
        if (out == nullptr || type != RequestValueType::Bool) {
            return false;
        }
        *out = bool_value;
        return true;
    }

    /// Reads value as signed 64-bit integer when type matches.
    bool as_int64(int64_t* out) const {
        if (out == nullptr || type != RequestValueType::Int64) {
            return false;
        }
        *out = int64_value;
        return true;
    }

    /// Reads value as unsigned 64-bit integer when type matches.
    bool as_uint64(uint64_t* out) const {
        if (out == nullptr || type != RequestValueType::UInt64) {
            return false;
        }
        *out = uint64_value;
        return true;
    }

    /// Reads value as IEEE-754 double when type matches.
    bool as_double(double* out) const {
        if (out == nullptr || type != RequestValueType::Double) {
            return false;
        }
        *out = double_value;
        return true;
    }

    /// Reads value as borrowed string view when type matches.
    bool as_string(std::string_view* out) const {
        if (out == nullptr || type != RequestValueType::String) {
            return false;
        }
        *out = string_value;
        return true;
    }

    /// Reads value as borrowed byte-span when type matches.
    bool as_bytes(std::span<const uint8_t>* out) const {
        if (out == nullptr || type != RequestValueType::Bytes) {
            return false;
        }
        *out = bytes_value;
        return true;
    }
};

/// One decoded request argument (`key=value`).
struct RequestArgView final {
    std::string_view key{};
    RequestValueView value{};
};

/// Borrowed decoded management request passed to command handlers.
struct Request final {
    /// Inner command path, for example `/system/status`.
    std::string_view path{};
    /// Borrowed decoded argument views.
    std::span<const RequestArgView> args{};
    /// True when request arrived signed and signature verification succeeded.
    bool signature_verified = false;
    /// True when verified signer has admin role.
    bool signer_is_admin = false;
    /// True when signed request passed nonce freshness validation.
    bool nonce_valid = false;
    /// True when bootstrap install request passed bootstrap-specific validation.
    bool bootstrap_verified = false;
    /// Borrowed signer key identifier bytes when request is signed.
    std::span<const uint8_t> signer_key_id{};
    /// Borrowed request nonce bytes from COSE/auth metadata when present.
    std::span<const uint8_t> nonce{};
    /// Borrowed bootstrap key bytes from COSE/auth metadata when present.
    std::span<const uint8_t> bootstrap_key{};
};

}  // namespace prf::control
