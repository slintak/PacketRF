#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace prf::test {

enum class TestCborValueType {
    Bool,
    UInt64,
    Int64,
    Double,
    String,
    Bytes,
};

class TestCborValue {
public:
    using Storage = std::variant<bool, uint64_t, int64_t, double, std::string, std::vector<uint8_t>>;

    TestCborValue() = default;
    explicit TestCborValue(bool v) : value_(v) {}
    explicit TestCborValue(uint64_t v) : value_(v) {}
    explicit TestCborValue(int64_t v) : value_(v) {}
    explicit TestCborValue(double v) : value_(v) {}
    explicit TestCborValue(std::string v) : value_(std::move(v)) {}
    explicit TestCborValue(std::vector<uint8_t> v) : value_(std::move(v)) {}

    [[nodiscard]] TestCborValueType type() const;
    [[nodiscard]] bool as_bool(bool* out) const;
    [[nodiscard]] bool as_uint64(uint64_t* out) const;
    [[nodiscard]] bool as_int64(int64_t* out) const;
    [[nodiscard]] bool as_double(double* out) const;
    [[nodiscard]] bool as_string(std::string* out) const;
    [[nodiscard]] bool as_bytes(std::vector<uint8_t>* out) const;

private:
    Storage value_{};
};

using TestTextMap = std::vector<std::pair<std::string, TestCborValue>>;
using TestUnsignedMap = std::vector<std::pair<uint64_t, TestCborValue>>;

[[nodiscard]] bool encode_text_keyed_map(const TestTextMap& entries, std::vector<uint8_t>* out);
[[nodiscard]] bool encode_unsigned_keyed_map_canonical(const TestUnsignedMap& entries, std::vector<uint8_t>* out);
[[nodiscard]] bool encode_control_request_payload(
    std::string_view command_path,
    const TestTextMap& args,
    std::vector<uint8_t>* out
);
[[nodiscard]] bool decode_text_keyed_map(std::span<const uint8_t> bytes, TestTextMap* out);
[[nodiscard]] bool decode_unsigned_keyed_map(std::span<const uint8_t> bytes, TestUnsignedMap* out);
[[nodiscard]] bool decode_control_data_values_map(std::span<const uint8_t> bytes, TestTextMap* out);
[[nodiscard]] const TestCborValue* find_text_key(const TestTextMap& map, const std::string& key);
[[nodiscard]] const TestCborValue* find_unsigned_key(const TestUnsignedMap& map, uint64_t key);

}  // namespace prf::test
