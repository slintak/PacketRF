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

bool decode_scalar_value(const CborValue& in, TestCborValue* const out) {
    if (out == nullptr) {
        return false;
    }
    const CborType t = cbor_value_get_type(&in);
    if (t == CborBooleanType) {
        bool v = false;
        if (cbor_value_get_boolean(&in, &v) != CborNoError) {
            return false;
        }
        *out = TestCborValue(v);
        return true;
    }
    if (t == CborIntegerType) {
        if (cbor_value_is_unsigned_integer(&in)) {
            uint64_t v = 0u;
            if (cbor_value_get_uint64(&in, &v) != CborNoError) {
                return false;
            }
            *out = TestCborValue(v);
            return true;
        }
        int64_t v = 0;
        if (cbor_value_get_int64_checked(&in, &v) != CborNoError) {
            return false;
        }
        *out = TestCborValue(v);
        return true;
    }
    if (t == CborDoubleType) {
        double v = 0.0;
        if (cbor_value_get_double(&in, &v) != CborNoError) {
            return false;
        }
        *out = TestCborValue(v);
        return true;
    }
    if (t == CborTextStringType) {
        std::string v{};
        if (!copy_text(in, &v)) {
            return false;
        }
        *out = TestCborValue(std::move(v));
        return true;
    }
    if (t == CborByteStringType) {
        std::vector<uint8_t> v{};
        if (!copy_bytes(in, &v)) {
            return false;
        }
        *out = TestCborValue(std::move(v));
        return true;
    }
    return false;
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

        TestCborValue v{};
        if (!decode_scalar_value(map_it, &v)) {
            return false;
        }
        out->emplace_back(std::move(key), std::move(v));

        err = cbor_value_advance(&map_it);
        if (err != CborNoError) {
            return false;
        }
    }

    err = cbor_value_leave_container(&it, &map_it);
    return err == CborNoError;
}

bool decode_unsigned_keyed_map(std::span<const uint8_t> bytes, TestUnsignedMap* const out) {
    if (out == nullptr) {
        return false;
    }
    out->clear();
    CborParser parser{};
    CborValue it{};
    if (cbor_parser_init(bytes.data(), bytes.size(), 0, &parser, &it) != CborNoError || !cbor_value_is_map(&it)) {
        return false;
    }
    CborValue map_it{};
    if (cbor_value_enter_container(&it, &map_it) != CborNoError) {
        return false;
    }
    while (!cbor_value_at_end(&map_it)) {
        if (!cbor_value_is_unsigned_integer(&map_it)) {
            return false;
        }
        uint64_t key = 0u;
        if (cbor_value_get_uint64(&map_it, &key) != CborNoError) {
            return false;
        }
        if (cbor_value_advance(&map_it) != CborNoError || cbor_value_at_end(&map_it)) {
            return false;
        }
        TestCborValue v{};
        if (!decode_scalar_value(map_it, &v)) {
            return false;
        }
        out->emplace_back(key, std::move(v));
        if (cbor_value_advance(&map_it) != CborNoError) {
            return false;
        }
    }
    return cbor_value_leave_container(&it, &map_it) == CborNoError;
}

bool decode_control_data_values_map(std::span<const uint8_t> bytes, TestTextMap* const out) {
    if (out == nullptr) {
        return false;
    }
    CborParser parser{};
    CborValue it{};
    if (cbor_parser_init(bytes.data(), bytes.size(), 0, &parser, &it) != CborNoError || !cbor_value_is_map(&it)) {
        return false;
    }
    CborValue map_it{};
    if (cbor_value_enter_container(&it, &map_it) != CborNoError) {
        return false;
    }
    bool kind_seen = false;
    bool kind_is_data = false;
    bool values_seen = false;
    TestTextMap values{};
    while (!cbor_value_at_end(&map_it)) {
        if (!cbor_value_is_unsigned_integer(&map_it)) {
            return false;
        }
        uint64_t key = 0u;
        if (cbor_value_get_uint64(&map_it, &key) != CborNoError) {
            return false;
        }
        if (cbor_value_advance(&map_it) != CborNoError || cbor_value_at_end(&map_it)) {
            return false;
        }
        if (key == 1u) {
            if (!cbor_value_is_unsigned_integer(&map_it)) {
                return false;
            }
            uint64_t kind = 0u;
            if (cbor_value_get_uint64(&map_it, &kind) != CborNoError) {
                return false;
            }
            kind_seen = true;
            kind_is_data = (kind == 2u);
        } else if (key == 30u) {
            CborValue values_it = map_it;
            if (!cbor_value_is_map(&values_it)) {
                return false;
            }
            CborValue inner{};
            if (cbor_value_enter_container(&values_it, &inner) != CborNoError) {
                return false;
            }
            values.clear();
            while (!cbor_value_at_end(&inner)) {
                if (!cbor_value_is_text_string(&inner)) {
                    return false;
                }
                std::string name{};
                if (!copy_text(inner, &name)) {
                    return false;
                }
                if (cbor_value_advance(&inner) != CborNoError || cbor_value_at_end(&inner)) {
                    return false;
                }
                TestCborValue v{};
                if (!decode_scalar_value(inner, &v)) {
                    return false;
                }
                values.emplace_back(std::move(name), std::move(v));
                if (cbor_value_advance(&inner) != CborNoError) {
                    return false;
                }
            }
            if (cbor_value_leave_container(&values_it, &inner) != CborNoError) {
                return false;
            }
            values_seen = true;
        }
        if (cbor_value_advance(&map_it) != CborNoError) {
            return false;
        }
    }
    if (!kind_seen || !kind_is_data || !values_seen) {
        return false;
    }
    *out = std::move(values);
    return cbor_value_leave_container(&it, &map_it) == CborNoError;
}

const TestCborValue* find_text_key(const TestTextMap& map, const std::string& key) {
    for (const auto& [k, v] : map) {
        if (k == key) {
            return &v;
        }
    }
    return nullptr;
}

const TestCborValue* find_unsigned_key(const TestUnsignedMap& map, const uint64_t key) {
    for (const auto& [k, v] : map) {
        if (k == key) {
            return &v;
        }
    }
    return nullptr;
}

}  // namespace prf::test
