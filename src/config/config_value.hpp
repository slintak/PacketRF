#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace prf::config {

enum class ConfigValueType : uint8_t {
    Bool = 0,
    Int64 = 1,
    UInt64 = 2,
    Double = 3,
    String = 4,
    Bytes = 5,
};

class ConfigValue final {
public:
    ConfigValue() = default;

    explicit ConfigValue(const bool value) : type_(ConfigValueType::Bool), storage_(value) {}
    explicit ConfigValue(const int64_t value) : type_(ConfigValueType::Int64), storage_(value) {}
    explicit ConfigValue(const uint64_t value) : type_(ConfigValueType::UInt64), storage_(value) {}
    explicit ConfigValue(const double value) : type_(ConfigValueType::Double), storage_(value) {}
    explicit ConfigValue(std::string value) : type_(ConfigValueType::String), storage_(std::move(value)) {}
    explicit ConfigValue(std::vector<uint8_t> value) : type_(ConfigValueType::Bytes), storage_(std::move(value)) {}

    ConfigValueType type() const { return type_; }

    bool as_bool(bool* out) const {
        if (out == nullptr || type_ != ConfigValueType::Bool) {
            return false;
        }
        *out = std::get<bool>(storage_);
        return true;
    }

    bool as_int64(int64_t* out) const {
        if (out == nullptr || type_ != ConfigValueType::Int64) {
            return false;
        }
        *out = std::get<int64_t>(storage_);
        return true;
    }

    bool as_uint64(uint64_t* out) const {
        if (out == nullptr || type_ != ConfigValueType::UInt64) {
            return false;
        }
        *out = std::get<uint64_t>(storage_);
        return true;
    }

    bool as_double(double* out) const {
        if (out == nullptr || type_ != ConfigValueType::Double) {
            return false;
        }
        *out = std::get<double>(storage_);
        return true;
    }

    bool as_string(std::string* out) const {
        if (out == nullptr || type_ != ConfigValueType::String) {
            return false;
        }
        *out = std::get<std::string>(storage_);
        return true;
    }

    bool as_string_view(std::string_view* out) const {
        if (out == nullptr || type_ != ConfigValueType::String) {
            return false;
        }
        const auto& value = std::get<std::string>(storage_);
        *out = std::string_view(value.data(), value.size());
        return true;
    }

    bool as_bytes(std::vector<uint8_t>* out) const {
        if (out == nullptr || type_ != ConfigValueType::Bytes) {
            return false;
        }
        *out = std::get<std::vector<uint8_t>>(storage_);
        return true;
    }

    bool as_bytes_view(std::span<const uint8_t>* out) const {
        if (out == nullptr || type_ != ConfigValueType::Bytes) {
            return false;
        }
        const auto& value = std::get<std::vector<uint8_t>>(storage_);
        *out = std::span<const uint8_t>(value.data(), value.size());
        return true;
    }

    bool operator==(const ConfigValue& other) const {
        return type_ == other.type_ && storage_ == other.storage_;
    }

    bool operator!=(const ConfigValue& other) const {
        return !(*this == other);
    }

private:
    ConfigValueType type_ = ConfigValueType::Bool;
    std::variant<bool, int64_t, uint64_t, double, std::string, std::vector<uint8_t>> storage_ = false;
};

}  // namespace prf::config
