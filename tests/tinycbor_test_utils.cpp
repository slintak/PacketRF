#include "tinycbor_test_utils.hpp"

#include <cbor.h>

namespace prf::test {
namespace {

bool copy_text(const CborValue& value, std::string* const out) {
    if (out == nullptr) {
        return false;
    }
    size_t len = 0u;
    CborError err = cbor_value_calculate_string_length(&value, &len);
    if (err != CborNoError) {
        return false;
    }
    std::string text(len, '\0');
    CborValue next = value;
    err = cbor_value_copy_text_string(&value, text.data(), &len, &next);
    if (err != CborNoError) {
        return false;
    }
    text.resize(len);
    *out = std::move(text);
    return true;
}

bool copy_bytes(const CborValue& value, std::vector<uint8_t>* const out) {
    if (out == nullptr) {
        return false;
    }
    size_t len = 0u;
    CborError err = cbor_value_calculate_string_length(&value, &len);
    if (err != CborNoError) {
        return false;
    }
    std::vector<uint8_t> bytes(len);
    CborValue next = value;
    err = cbor_value_copy_byte_string(&value, bytes.data(), &len, &next);
    if (err != CborNoError) {
        return false;
    }
    bytes.resize(len);
    *out = std::move(bytes);
    return true;
}

}  // namespace

TestCborValueType TestCborValue::type() const {
    if (std::holds_alternative<bool>(value_)) {
        return TestCborValueType::Bool;
    }
    if (std::holds_alternative<uint64_t>(value_)) {
        return TestCborValueType::UInt64;
    }
    if (std::holds_alternative<int64_t>(value_)) {
        return TestCborValueType::Int64;
    }
    if (std::holds_alternative<double>(value_)) {
        return TestCborValueType::Double;
    }
    if (std::holds_alternative<std::string>(value_)) {
        return TestCborValueType::String;
    }
    return TestCborValueType::Bytes;
}

bool TestCborValue::as_bool(bool* const out) const {
    if (out == nullptr || !std::holds_alternative<bool>(value_)) {
        return false;
    }
    *out = std::get<bool>(value_);
    return true;
}

bool TestCborValue::as_uint64(uint64_t* const out) const {
    if (out == nullptr || !std::holds_alternative<uint64_t>(value_)) {
        return false;
    }
    *out = std::get<uint64_t>(value_);
    return true;
}

bool TestCborValue::as_int64(int64_t* const out) const {
    if (out == nullptr || !std::holds_alternative<int64_t>(value_)) {
        return false;
    }
    *out = std::get<int64_t>(value_);
    return true;
}

bool TestCborValue::as_double(double* const out) const {
    if (out == nullptr || !std::holds_alternative<double>(value_)) {
        return false;
    }
    *out = std::get<double>(value_);
    return true;
}

bool TestCborValue::as_string(std::string* const out) const {
    if (out == nullptr || !std::holds_alternative<std::string>(value_)) {
        return false;
    }
    *out = std::get<std::string>(value_);
    return true;
}

bool TestCborValue::as_bytes(std::vector<uint8_t>* const out) const {
    if (out == nullptr || !std::holds_alternative<std::vector<uint8_t>>(value_)) {
        return false;
    }
    *out = std::get<std::vector<uint8_t>>(value_);
    return true;
}

bool decode_text_keyed_map(std::span<const uint8_t> bytes, TestTextMap* const out) {
    if (out == nullptr) {
        return false;
    }
    out->clear();

    CborParser parser{};
    CborValue it{};
    CborError err = cbor_parser_init(bytes.data(), bytes.size(), 0, &parser, &it);
    if (err != CborNoError || !cbor_value_is_map(&it)) {
        return false;
    }

    CborValue map_it{};
    err = cbor_value_enter_container(&it, &map_it);
    if (err != CborNoError) {
        return false;
    }

    while (!cbor_value_at_end(&map_it)) {
        if (!cbor_value_is_text_string(&map_it)) {
            return false;
        }
        std::string key{};
        if (!copy_text(map_it, &key)) {
            return false;
        }
        err = cbor_value_advance(&map_it);
        if (err != CborNoError || cbor_value_at_end(&map_it)) {
            return false;
        }

        const CborType t = cbor_value_get_type(&map_it);
        if (t == CborBooleanType) {
            bool v = false;
            err = cbor_value_get_boolean(&map_it, &v);
            if (err != CborNoError) {
                return false;
            }
            out->emplace_back(std::move(key), TestCborValue(v));
        } else if (t == CborIntegerType) {
            if (cbor_value_is_unsigned_integer(&map_it)) {
                uint64_t v = 0u;
                err = cbor_value_get_uint64(&map_it, &v);
                if (err != CborNoError) {
                    return false;
                }
                out->emplace_back(std::move(key), TestCborValue(v));
            } else {
                int64_t v = 0;
                err = cbor_value_get_int64_checked(&map_it, &v);
                if (err != CborNoError) {
                    return false;
                }
                out->emplace_back(std::move(key), TestCborValue(v));
            }
        } else if (t == CborDoubleType) {
            double v = 0.0;
            err = cbor_value_get_double(&map_it, &v);
            if (err != CborNoError) {
                return false;
            }
            out->emplace_back(std::move(key), TestCborValue(v));
        } else if (t == CborTextStringType) {
            std::string v{};
            if (!copy_text(map_it, &v)) {
                return false;
            }
            out->emplace_back(std::move(key), TestCborValue(std::move(v)));
        } else if (t == CborByteStringType) {
            std::vector<uint8_t> v{};
            if (!copy_bytes(map_it, &v)) {
                return false;
            }
            out->emplace_back(std::move(key), TestCborValue(std::move(v)));
        } else {
            return false;
        }

        err = cbor_value_advance(&map_it);
        if (err != CborNoError) {
            return false;
        }
    }

    err = cbor_value_leave_container(&it, &map_it);
    return err == CborNoError;
}

const TestCborValue* find_text_key(const TestTextMap& map, const std::string& key) {
    for (const auto& [k, v] : map) {
        if (k == key) {
            return &v;
        }
    }
    return nullptr;
}

}  // namespace prf::test
