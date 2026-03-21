#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace prf::cbor {

/// Supported scalar value categories for the embedded CBOR subset used by firmware.
enum class ValueType : uint8_t {
    Bool = 0,
    Int64 = 1,
    UInt64 = 2,
    Double = 3,
    String = 4,
    Bytes = 5,
};

/// Strongly typed scalar value used by CBOR map encoding and decoding.
///
/// This class intentionally supports only a small scalar subset that is needed by
/// configuration and management payloads. The subset keeps parser behavior bounded
/// and deterministic on constrained targets.
class Value final {
public:
    Value() = default;

    explicit Value(const bool value) : type_(ValueType::Bool), storage_(value) {}
    explicit Value(const int64_t value) : type_(ValueType::Int64), storage_(value) {}
    explicit Value(const uint64_t value) : type_(ValueType::UInt64), storage_(value) {}
    explicit Value(const double value) : type_(ValueType::Double), storage_(value) {}
    explicit Value(std::string value) : type_(ValueType::String), storage_(std::move(value)) {}
    explicit Value(std::vector<uint8_t> value) : type_(ValueType::Bytes), storage_(std::move(value)) {}

    /// Returns active value type.
    ValueType type() const { return type_; }

    /// Reads boolean value when type is `ValueType::Bool`.
    bool as_bool(bool* out) const {
        if (out == nullptr || type_ != ValueType::Bool) {
            return false;
        }
        *out = std::get<bool>(storage_);
        return true;
    }

    /// Reads signed integer value when type is `ValueType::Int64`.
    bool as_int64(int64_t* out) const {
        if (out == nullptr || type_ != ValueType::Int64) {
            return false;
        }
        *out = std::get<int64_t>(storage_);
        return true;
    }

    /// Reads unsigned integer value when type is `ValueType::UInt64`.
    bool as_uint64(uint64_t* out) const {
        if (out == nullptr || type_ != ValueType::UInt64) {
            return false;
        }
        *out = std::get<uint64_t>(storage_);
        return true;
    }

    /// Reads floating-point value when type is `ValueType::Double`.
    bool as_double(double* out) const {
        if (out == nullptr || type_ != ValueType::Double) {
            return false;
        }
        *out = std::get<double>(storage_);
        return true;
    }

    /// Reads string value when type is `ValueType::String`.
    bool as_string(std::string* out) const {
        if (out == nullptr || type_ != ValueType::String) {
            return false;
        }
        *out = std::get<std::string>(storage_);
        return true;
    }

    /// Reads byte array when type is `ValueType::Bytes`.
    bool as_bytes(std::vector<uint8_t>* out) const {
        if (out == nullptr || type_ != ValueType::Bytes) {
            return false;
        }
        *out = std::get<std::vector<uint8_t>>(storage_);
        return true;
    }

    bool operator==(const Value& other) const {
        return type_ == other.type_ && storage_ == other.storage_;
    }

    bool operator!=(const Value& other) const {
        return !(*this == other);
    }

private:
    ValueType type_ = ValueType::Bool;
    std::variant<bool, int64_t, uint64_t, double, std::string, std::vector<uint8_t>> storage_ = false;
};

}  // namespace prf::cbor
