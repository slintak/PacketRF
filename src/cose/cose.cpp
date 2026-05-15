#include "cose/cose.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <cbor.h>

#include "crypto/ed25519.hpp"

namespace prf::cose {

using prf::crypto::Ed25519PublicKey;
using prf::crypto::Ed25519Signature;
using prf::crypto::KeyId;

namespace {

constexpr uint64_t kCoseHeaderAlg = 1u;
constexpr uint64_t kCoseHeaderContentType = 3u;
constexpr uint64_t kCoseHeaderKid = 4u;

constexpr size_t kSignatureSize = prf::crypto::Ed25519Signature{}.size();
constexpr size_t kMaxProtectedHeadersBytes = 192u;

bool ok(const CborError err) {
    return err == CborNoError;
}

size_t encoded_uint_size(const uint64_t value) {
    if (value <= 23u) {
        return 1u;
    }
    if (value <= 0xFFu) {
        return 2u;
    }
    if (value <= 0xFFFFu) {
        return 3u;
    }
    return 5u;
}

size_t encoded_bstr_size(const size_t payload_size) {
    return encoded_uint_size(payload_size) + payload_size;
}

size_t cose_sign1_envelope_size(const size_t protected_headers_size, const size_t payload_size) {
    return 1u + encoded_bstr_size(protected_headers_size) + 1u + encoded_bstr_size(payload_size) +
           encoded_bstr_size(kSignatureSize);
}

bool copy_bstr_view(
    CborValue* const value,
    const uint8_t* const bytes_end,
    std::span<const uint8_t>* const out_bytes
) {
    if (value == nullptr || out_bytes == nullptr || bytes_end == nullptr || !cbor_value_is_valid(value) ||
        cbor_value_get_type(value) != CborByteStringType || !cbor_value_is_length_known(value)) {
        return false;
    }

    size_t payload_size = 0u;
    if (!ok(cbor_value_calculate_string_length(value, &payload_size))) {
        return false;
    }

    const uint8_t* const item_begin = cbor_value_get_next_byte(value);
    if (item_begin == nullptr || item_begin > bytes_end) {
        return false;
    }

    CborValue next = *value;
    size_t ignored_len = payload_size;
    if (!ok(cbor_value_copy_byte_string(value, nullptr, &ignored_len, &next))) {
        return false;
    }

    const uint8_t* const item_end = cbor_value_get_next_byte(&next);
    if (item_end == nullptr || item_end < item_begin || item_end > bytes_end) {
        return false;
    }

    const size_t item_size = static_cast<size_t>(item_end - item_begin);
    if (payload_size > item_size) {
        return false;
    }

    *out_bytes = std::span<const uint8_t>(item_end - payload_size, payload_size);
    *value = next;
    return true;
}

bool parse_unsigned_value(CborValue* const value, uint64_t* const out) {
    if (value == nullptr || out == nullptr || !cbor_value_is_valid(value) || cbor_value_get_type(value) != CborIntegerType ||
        cbor_value_is_negative_integer(value)) {
        return false;
    }
    return ok(cbor_value_get_uint64(value, out));
}

bool decode_protected_headers(const std::span<const uint8_t> bytes, CoseSign1View* const out_view) {
    if (out_view == nullptr) {
        return false;
    }
    CborParser parser{};
    CborValue map_value{};
    if (!ok(cbor_parser_init(bytes.data(), bytes.size(), 0, &parser, &map_value)) || !ok(cbor_value_validate_basic(&map_value)) ||
        cbor_value_get_type(&map_value) != CborMapType || !cbor_value_is_length_known(&map_value)) {
        return false;
    }

    size_t entry_count = 0u;
    if (!ok(cbor_value_get_map_length(&map_value, &entry_count)) || entry_count < 2u || entry_count > 6u) {
        return false;
    }

    CborValue it{};
    if (!ok(cbor_value_enter_container(&map_value, &it))) {
        return false;
    }

    bool seen_alg = false;
    bool seen_kid = false;
    bool seen_content_format = false;
    bool seen_nonce = false;
    bool seen_bootstrap_code = false;
    bool seen_bootstrap_key = false;
    out_view->has_content_format = false;
    out_view->content_format = 0u;
    out_view->key_id = {};
    out_view->nonce = {};
    out_view->bootstrap_key = {};
    out_view->has_bootstrap_code = false;
    out_view->bootstrap_code = 0u;

    for (size_t i = 0u; i < entry_count; ++i) {
        if (cbor_value_at_end(&it)) {
            return false;
        }
        uint64_t label = 0u;
        if (!parse_unsigned_value(&it, &label) || !ok(cbor_value_advance(&it))) {
            return false;
        }
        if (cbor_value_at_end(&it)) {
            return false;
        }

        switch (label) {
            case kCoseHeaderAlg: {
                if (seen_alg || cbor_value_get_type(&it) != CborIntegerType || !cbor_value_is_negative_integer(&it)) {
                    return false;
                }
                int64_t alg = 0;
                if (!ok(cbor_value_get_int64_checked(&it, &alg)) || alg != kCoseAlgEdDSA || !ok(cbor_value_advance(&it))) {
                    return false;
                }
                seen_alg = true;
                break;
            }
            case kCoseHeaderContentType: {
                if (seen_content_format) {
                    return false;
                }
                uint64_t cf = 0u;
                if (!parse_unsigned_value(&it, &cf) || cf > 0xFFFFu || !ok(cbor_value_advance(&it))) {
                    return false;
                }
                out_view->has_content_format = true;
                out_view->content_format = static_cast<uint16_t>(cf);
                seen_content_format = true;
                break;
            }
            case kCoseHeaderKid: {
                if (seen_kid || !copy_bstr_view(&it, bytes.data() + bytes.size(), &out_view->key_id) || out_view->key_id.empty()) {
                    return false;
                }
                seen_kid = true;
                break;
            }
            case kPacketRfHeaderNonce: {
                if (seen_nonce || !copy_bstr_view(&it, bytes.data() + bytes.size(), &out_view->nonce) ||
                    out_view->nonce.size() != kPacketRfNonceSize) {
                    return false;
                }
                seen_nonce = true;
                break;
            }
            case kPacketRfHeaderBootstrapCode: {
                if (seen_bootstrap_code) {
                    return false;
                }
                uint64_t code = 0u;
                if (!parse_unsigned_value(&it, &code) || code > 15u || !ok(cbor_value_advance(&it))) {
                    return false;
                }
                out_view->has_bootstrap_code = true;
                out_view->bootstrap_code = static_cast<uint8_t>(code);
                seen_bootstrap_code = true;
                break;
            }
            case kPacketRfHeaderBootstrapKey: {
                if (seen_bootstrap_key || !copy_bstr_view(&it, bytes.data() + bytes.size(), &out_view->bootstrap_key) ||
                    out_view->bootstrap_key.size() != Ed25519PublicKey{}.size()) {
                    return false;
                }
                seen_bootstrap_key = true;
                break;
            }
            default:
                return false;
        }
    }
    if (!cbor_value_at_end(&it)) {
        return false;
    }
    if (!ok(cbor_value_leave_container(&map_value, &it)) ||
        cbor_value_get_next_byte(&map_value) != bytes.data() + bytes.size()) {
        return false;
    }
    return seen_alg && seen_kid;
}

bool copy_signature(const std::span<const uint8_t> bytes, Ed25519Signature* const out_signature) {
    if (out_signature == nullptr || bytes.size() != out_signature->size()) {
        return false;
    }
    std::memcpy(out_signature->data(), bytes.data(), bytes.size());
    return true;
}

bool encode_protected_headers_into(
    const std::span<const uint8_t> key_id,
    const bool has_content_format,
    const uint16_t content_format,
    const PacketRfAuthHeadersView auth_headers,
    const std::span<uint8_t> out_buffer,
    std::span<const uint8_t>* const out_bytes
) {
    if (out_bytes == nullptr || key_id.empty()) {
        return false;
    }
    const size_t entry_count = 2u +
        (has_content_format ? 1u : 0u) +
        (!auth_headers.nonce.empty() ? 1u : 0u) +
        (auth_headers.has_bootstrap_code ? 1u : 0u) +
        (!auth_headers.bootstrap_key.empty() ? 1u : 0u);

    CborEncoder root{};
    CborEncoder map{};
    cbor_encoder_init(&root, out_buffer.data(), out_buffer.size(), 0);
    if (!ok(cbor_encoder_create_map(&root, &map, entry_count)) || !ok(cbor_encode_uint(&map, kCoseHeaderAlg)) ||
        !ok(cbor_encode_int(&map, kCoseAlgEdDSA))) {
        return false;
    }

    if (has_content_format &&
        (!ok(cbor_encode_uint(&map, kCoseHeaderContentType)) || !ok(cbor_encode_uint(&map, content_format)))) {
        return false;
    }
    if (!ok(cbor_encode_uint(&map, kCoseHeaderKid)) ||
        !ok(cbor_encode_byte_string(&map, key_id.data(), key_id.size()))) {
        return false;
    }

    if (!auth_headers.nonce.empty() &&
        (!ok(cbor_encode_uint(&map, kPacketRfHeaderNonce)) ||
         !ok(cbor_encode_byte_string(&map, auth_headers.nonce.data(), auth_headers.nonce.size())))) {
        return false;
    }

    if (auth_headers.has_bootstrap_code &&
        (!ok(cbor_encode_uint(&map, kPacketRfHeaderBootstrapCode)) ||
         !ok(cbor_encode_uint(&map, auth_headers.bootstrap_code)))) {
        return false;
    }

    if (!auth_headers.bootstrap_key.empty() &&
        (!ok(cbor_encode_uint(&map, kPacketRfHeaderBootstrapKey)) ||
         !ok(cbor_encode_byte_string(&map, auth_headers.bootstrap_key.data(), auth_headers.bootstrap_key.size())))) {
        return false;
    }

    if (!ok(cbor_encoder_close_container_checked(&root, &map))) {
        return false;
    }

    *out_bytes = out_buffer.first(cbor_encoder_get_buffer_size(&root, out_buffer.data()));
    return true;
}

bool encode_cose_sign1_envelope_into(
    const std::span<const uint8_t> protected_headers,
    const std::span<const uint8_t> payload,
    const Ed25519Signature& signature,
    const std::span<uint8_t> out_buffer,
    std::span<const uint8_t>* const out_bytes
) {
    if (out_bytes == nullptr) {
        return false;
    }
    CborEncoder root{};
    CborEncoder array{};
    CborEncoder unprotected{};
    cbor_encoder_init(&root, out_buffer.data(), out_buffer.size(), 0);
    if (!ok(cbor_encoder_create_array(&root, &array, 4u)) ||
        !ok(cbor_encode_byte_string(&array, protected_headers.data(), protected_headers.size())) ||
        !ok(cbor_encoder_create_map(&array, &unprotected, 0u)) || !ok(cbor_encoder_close_container_checked(&array, &unprotected)) ||
        !ok(cbor_encode_byte_string(&array, payload.data(), payload.size())) ||
        !ok(cbor_encode_byte_string(&array, signature.data(), signature.size())) ||
        !ok(cbor_encoder_close_container_checked(&root, &array))) {
        return false;
    }
    *out_bytes = out_buffer.first(cbor_encoder_get_buffer_size(&root, out_buffer.data()));
    return true;
}

}  // namespace

bool cose_sign1_tbs_into(
    const std::span<const uint8_t> protected_headers,
    const std::span<const uint8_t> payload,
    const std::span<uint8_t> scratch,
    std::span<const uint8_t>* const out_bytes
) {
    if (out_bytes == nullptr) {
        return false;
    }

    CborEncoder root{};
    CborEncoder array{};
    cbor_encoder_init(&root, scratch.data(), scratch.size(), 0);
    if (!ok(cbor_encoder_create_array(&root, &array, 4u)) || !ok(cbor_encode_text_stringz(&array, "Signature1")) ||
        !ok(cbor_encode_byte_string(&array, protected_headers.data(), protected_headers.size())) ||
        !ok(cbor_encode_byte_string(&array, nullptr, 0u)) ||
        !ok(cbor_encode_byte_string(&array, payload.data(), payload.size())) ||
        !ok(cbor_encoder_close_container_checked(&root, &array))) {
        return false;
    }
    *out_bytes = scratch.first(cbor_encoder_get_buffer_size(&root, scratch.data()));
    return true;
}

bool cose_sign1_encode_into(
    const std::span<const uint8_t> payload,
    const std::span<const uint8_t> key_id,
    const bool has_content_format,
    const uint16_t content_format,
    const Ed25519Signature& signature,
    const std::span<uint8_t> out_buffer,
    const PacketRfAuthHeadersView auth_headers,
    std::span<const uint8_t>* const out_bytes
) {
    if (out_bytes == nullptr || key_id.empty()) {
        return false;
    }

    std::array<uint8_t, kMaxProtectedHeadersBytes> protected_storage{};
    std::span<const uint8_t> protected_headers{};
    if (!encode_protected_headers_into(key_id, has_content_format, content_format, auth_headers, protected_storage, &protected_headers)) {
        return false;
    }

    return encode_cose_sign1_envelope_into(protected_headers, payload, signature, out_buffer, out_bytes);
}

bool cose_sign1_decode_view(const std::span<const uint8_t> bytes, CoseSign1View* const out_view) {
    if (out_view == nullptr) {
        return false;
    }
    *out_view = CoseSign1View{};

    CborParser parser{};
    CborValue array_value{};
    if (!ok(cbor_parser_init(bytes.data(), bytes.size(), 0, &parser, &array_value)) || !ok(cbor_value_validate_basic(&array_value)) ||
        cbor_value_get_type(&array_value) != CborArrayType || !cbor_value_is_length_known(&array_value)) {
        return false;
    }
    size_t item_count = 0u;
    if (!ok(cbor_value_get_array_length(&array_value, &item_count)) || item_count != 4u) {
        return false;
    }
    CborValue it{};
    if (!ok(cbor_value_enter_container(&array_value, &it))) {
        return false;
    }

    if (!copy_bstr_view(&it, bytes.data() + bytes.size(), &out_view->protected_headers)) {
        return false;
    }

    if (cbor_value_at_end(&it) || cbor_value_get_type(&it) != CborMapType || !cbor_value_is_length_known(&it)) {
        return false;
    }
    size_t unprotected_count = 0u;
    if (!ok(cbor_value_get_map_length(&it, &unprotected_count)) || unprotected_count != 0u || !ok(cbor_value_advance(&it))) {
        return false;
    }

    if (cbor_value_at_end(&it) || !copy_bstr_view(&it, bytes.data() + bytes.size(), &out_view->payload)) {
        return false;
    }
    if (cbor_value_at_end(&it) || !copy_bstr_view(&it, bytes.data() + bytes.size(), &out_view->signature)) {
        return false;
    }
    if (out_view->signature.size() != kSignatureSize || !cbor_value_at_end(&it) || !ok(cbor_value_leave_container(&array_value, &it)) ||
        cbor_value_get_next_byte(&array_value) != bytes.data() + bytes.size()) {
        return false;
    }
    return decode_protected_headers(out_view->protected_headers, out_view);
}

bool cose_sign1_verify_view(
    const std::span<const uint8_t> bytes,
    const IKeyService* const key_service,
    const std::span<uint8_t> scratch,
    CoseSign1View* const out_view,
    bool* const out_verified
) {
    if (out_view == nullptr || out_verified == nullptr) {
        return false;
    }
    *out_verified = false;
    if (!cose_sign1_decode_view(bytes, out_view)) {
        return false;
    }
    if (key_service == nullptr) {
        return true;
    }

    std::span<const uint8_t> tbs{};
    if (!cose_sign1_tbs_into(out_view->protected_headers, out_view->payload, scratch, &tbs)) {
        return false;
    }
    Ed25519Signature signature{};
    if (!copy_signature(out_view->signature, &signature)) {
        return false;
    }
    *out_verified = key_service->verify(tbs, signature, out_view->key_id);
    return true;
}

bool cose_sign1_verify_with_public_key_view(
    const std::span<const uint8_t> bytes,
    const Ed25519PublicKey& public_key,
    const std::span<uint8_t> scratch,
    CoseSign1View* const out_view,
    bool* const out_verified
) {
    if (out_view == nullptr || out_verified == nullptr) {
        return false;
    }
    *out_verified = false;
    if (!cose_sign1_decode_view(bytes, out_view)) {
        return false;
    }

    std::span<const uint8_t> tbs{};
    if (!cose_sign1_tbs_into(out_view->protected_headers, out_view->payload, scratch, &tbs)) {
        return false;
    }
    Ed25519Signature signature{};
    if (!copy_signature(out_view->signature, &signature)) {
        return false;
    }
    *out_verified = prf::crypto::Ed25519::verify(public_key, tbs.data(), tbs.size(), signature);
    return true;
}

bool cose_sign1_sign_into(
    const IKeyService& key_service,
    const std::span<uint8_t> tx_buffer,
    const std::span<const uint8_t> payload,
    const bool has_content_format,
    const uint16_t content_format,
    const std::span<uint8_t> scratch,
    const PacketRfAuthHeadersView auth_headers,
    std::span<const uint8_t>* const out_bytes
) {
    if (out_bytes == nullptr) {
        return false;
    }

    Ed25519PublicKey public_key{};
    KeyId key_id{};
    if (!key_service.device_identity(&public_key, &key_id)) {
        return false;
    }
    (void)public_key;

    std::array<uint8_t, kMaxProtectedHeadersBytes> protected_storage{};
    std::span<const uint8_t> protected_headers{};
    if (!encode_protected_headers_into(key_id, has_content_format, content_format, auth_headers, protected_storage, &protected_headers)) {
        return false;
    }

    std::span<const uint8_t> tbs{};
    if (!cose_sign1_tbs_into(protected_headers, payload, scratch, &tbs)) {
        return false;
    }

    Ed25519Signature signature{};
    if (!key_service.sign(tbs, &signature)) {
        return false;
    }

    const size_t payload_offset = 1u + encoded_bstr_size(protected_headers.size()) + 1u + encoded_uint_size(payload.size());
    const size_t total_size = cose_sign1_envelope_size(protected_headers.size(), payload.size());
    if (total_size > tx_buffer.size()) {
        return false;
    }

    const uint8_t* const tx_begin = tx_buffer.data();
    const uint8_t* const tx_end = tx_begin + tx_buffer.size();
    const uint8_t* const payload_begin = payload.data();
    const uint8_t* const payload_end = payload_begin + payload.size();
    const bool payload_in_tx = payload_begin >= tx_begin && payload_end <= tx_end;
    if (payload_in_tx) {
        std::memmove(tx_buffer.data() + payload_offset, payload_begin, payload.size());
    } else {
        std::memcpy(tx_buffer.data() + payload_offset, payload.data(), payload.size());
    }

    std::span<const uint8_t> payload_to_encode = payload;
    if (payload_in_tx) {
        payload_to_encode = tx_buffer.subspan(payload_offset, payload.size());
    }

    return encode_cose_sign1_envelope_into(protected_headers, payload_to_encode, signature, tx_buffer, out_bytes);
}

}  // namespace prf::cose
