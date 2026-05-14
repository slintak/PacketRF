#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <cbor.h>

namespace prf::tinycbor_helpers {

using ScalarValue = std::variant<bool, uint64_t, int64_t, double, std::string, std::vector<uint8_t>>;
using TextKeyedEntries = std::vector<std::pair<std::string, ScalarValue>>;

inline bool decode_scalar_value(const CborValue& in, ScalarValue* const out) {
    if (out == nullptr) {
        return false;
    }
    const CborType t = cbor_value_get_type(&in);
    if (t == CborBooleanType) {
        bool v = false;
        if (cbor_value_get_boolean(&in, &v) != CborNoError) {
            return false;
        }
        *out = v;
        return true;
    }
    if (t == CborIntegerType) {
        if (cbor_value_is_unsigned_integer(&in)) {
            uint64_t v = 0u;
            if (cbor_value_get_uint64(&in, &v) != CborNoError) {
                return false;
            }
            *out = v;
            return true;
        }
        int64_t v = 0;
        if (cbor_value_get_int64_checked(&in, &v) != CborNoError) {
            return false;
        }
        *out = v;
        return true;
    }
    if (t == CborHalfFloatType || t == CborFloatType || t == CborDoubleType) {
        double v = 0.0;
        if (cbor_value_get_double(&in, &v) != CborNoError) {
            return false;
        }
        *out = v;
        return true;
    }
    if (t == CborTextStringType) {
        size_t len = 0u;
        if (cbor_value_calculate_string_length(&in, &len) != CborNoError) {
            return false;
        }
        std::string text(len, '\0');
        CborValue next = in;
        if (cbor_value_copy_text_string(&in, text.data(), &len, &next) != CborNoError) {
            return false;
        }
        text.resize(len);
        *out = std::move(text);
        return true;
    }
    if (t == CborByteStringType) {
        size_t len = 0u;
        if (cbor_value_calculate_string_length(&in, &len) != CborNoError) {
            return false;
        }
        std::vector<uint8_t> bytes(len);
        CborValue next = in;
        if (cbor_value_copy_byte_string(&in, bytes.data(), &len, &next) != CborNoError) {
            return false;
        }
        bytes.resize(len);
        *out = std::move(bytes);
        return true;
    }
    return false;
}

inline bool decode_text_keyed_map(std::span<const uint8_t> bytes, TextKeyedEntries* const out, const bool strict = true) {
    if (out == nullptr) {
        return false;
    }
    out->clear();
    CborParser parser{};
    CborValue root{};
    CborError err = cbor_parser_init(bytes.data(), bytes.size(), 0, &parser, &root);
    if (err != CborNoError || !cbor_value_is_map(&root)) {
        return false;
    }
    if (strict && !cbor_value_is_length_known(&root)) {
        return false;
    }
    CborValue it{};
    err = cbor_value_enter_container(&root, &it);
    if (err != CborNoError) {
        return false;
    }
    while (!cbor_value_at_end(&it)) {
        if (!cbor_value_is_text_string(&it)) {
            return false;
        }
        size_t key_len = 0u;
        if (cbor_value_calculate_string_length(&it, &key_len) != CborNoError) {
            return false;
        }
        std::string key(key_len, '\0');
        CborValue next = it;
        if (cbor_value_copy_text_string(&it, key.data(), &key_len, &next) != CborNoError) {
            return false;
        }
        key.resize(key_len);
        if (cbor_value_advance(&it) != CborNoError || cbor_value_at_end(&it)) {
            return false;
        }
        ScalarValue value{};
        if (!decode_scalar_value(it, &value)) {
            return false;
        }
        out->emplace_back(std::move(key), std::move(value));
        if (cbor_value_advance(&it) != CborNoError) {
            return false;
        }
    }
    if (cbor_value_leave_container(&root, &it) != CborNoError) {
        return false;
    }
    if (strict) {
        const uint8_t* const next = cbor_value_get_next_byte(&root);
        return next == (bytes.data() + bytes.size());
    }
    return true;
}

inline bool encode_scalar_value(CborEncoder* const enc, const ScalarValue& value) {
    if (enc == nullptr) {
        return false;
    }
    if (const auto* b = std::get_if<bool>(&value)) {
        return cbor_encode_boolean(enc, *b) == CborNoError;
    }
    if (const auto* u = std::get_if<uint64_t>(&value)) {
        return cbor_encode_uint(enc, *u) == CborNoError;
    }
    if (const auto* i = std::get_if<int64_t>(&value)) {
        return cbor_encode_int(enc, *i) == CborNoError;
    }
    if (const auto* d = std::get_if<double>(&value)) {
        return cbor_encode_double(enc, *d) == CborNoError;
    }
    if (const auto* s = std::get_if<std::string>(&value)) {
        return cbor_encode_text_string(enc, s->data(), s->size()) == CborNoError;
    }
    const auto* bytes = std::get_if<std::vector<uint8_t>>(&value);
    return bytes != nullptr && cbor_encode_byte_string(enc, bytes->data(), bytes->size()) == CborNoError;
}

inline bool encode_text_keyed_map(const TextKeyedEntries& entries, std::vector<uint8_t>* const out) {
    if (out == nullptr) {
        return false;
    }
    std::vector<uint8_t> bytes(512u);
    for (;;) {
        CborEncoder root{};
        cbor_encoder_init(&root, bytes.data(), bytes.size(), 0);
        CborEncoder map{};
        CborError err = cbor_encoder_create_map(&root, &map, entries.size());
        if (err != CborNoError) {
            return false;
        }
        bool ok = true;
        for (const auto& [k, v] : entries) {
            if (cbor_encode_text_string(&map, k.data(), k.size()) != CborNoError || !encode_scalar_value(&map, v)) {
                ok = false;
                break;
            }
        }
        if (ok) {
            err = cbor_encoder_close_container(&root, &map);
            ok = (err == CborNoError);
        }
        if (ok) {
            const size_t used = cbor_encoder_get_buffer_size(&root, bytes.data());
            out->assign(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(used));
            return true;
        }
        const size_t extra = cbor_encoder_get_extra_bytes_needed(&root);
        if (extra == 0u || bytes.size() > (128u * 1024u)) {
            return false;
        }
        bytes.resize(bytes.size() + extra + 64u);
    }
}

}  // namespace prf::tinycbor_helpers
