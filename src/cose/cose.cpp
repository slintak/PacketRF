#include "cose/cose.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "crypto/ed25519.hpp"

namespace prf::cose {

using prf::crypto::Ed25519PublicKey;
using prf::crypto::Ed25519Signature;
using prf::crypto::KeyId;

namespace {

constexpr uint8_t kMajorUnsigned = 0u;
constexpr uint8_t kMajorNegative = 1u;
constexpr uint8_t kMajorBytes = 2u;
constexpr uint8_t kMajorText = 3u;
constexpr uint8_t kMajorArray = 4u;
constexpr uint8_t kMajorMap = 5u;

constexpr uint64_t kCoseHeaderAlg = 1u;
constexpr uint64_t kCoseHeaderContentType = 3u;
constexpr uint64_t kCoseHeaderKid = 4u;

constexpr size_t kSignatureSize = prf::crypto::Ed25519Signature{}.size();
constexpr size_t kMaxProtectedHeadersBytes = 192u;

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

bool append_raw(const std::span<uint8_t> out, size_t* const cursor, const std::span<const uint8_t> bytes) {
    if (cursor == nullptr || *cursor > out.size() || out.size() - *cursor < bytes.size()) {
        return false;
    }
    std::memcpy(out.data() + *cursor, bytes.data(), bytes.size());
    *cursor += bytes.size();
    return true;
}

bool append_uint(const std::span<uint8_t> out, size_t* const cursor, const uint8_t major, const uint64_t value) {
    if (cursor == nullptr) {
        return false;
    }
    if (value <= 23u) {
        const uint8_t byte = static_cast<uint8_t>((major << 5) | static_cast<uint8_t>(value));
        return append_raw(out, cursor, std::span<const uint8_t>(&byte, 1u));
    }

    std::array<uint8_t, 5> encoded{};
    size_t count = 0u;
    if (value <= 0xFFu) {
        encoded[count++] = static_cast<uint8_t>((major << 5) | 24u);
        encoded[count++] = static_cast<uint8_t>(value);
    } else if (value <= 0xFFFFu) {
        encoded[count++] = static_cast<uint8_t>((major << 5) | 25u);
        encoded[count++] = static_cast<uint8_t>((value >> 8) & 0xFFu);
        encoded[count++] = static_cast<uint8_t>(value & 0xFFu);
    } else {
        encoded[count++] = static_cast<uint8_t>((major << 5) | 26u);
        encoded[count++] = static_cast<uint8_t>((value >> 24) & 0xFFu);
        encoded[count++] = static_cast<uint8_t>((value >> 16) & 0xFFu);
        encoded[count++] = static_cast<uint8_t>((value >> 8) & 0xFFu);
        encoded[count++] = static_cast<uint8_t>(value & 0xFFu);
    }
    return append_raw(out, cursor, std::span<const uint8_t>(encoded.data(), count));
}

bool append_negative_i64(const std::span<uint8_t> out, size_t* const cursor, const int64_t value) {
    if (value >= 0) {
        return false;
    }
    return append_uint(out, cursor, kMajorNegative, static_cast<uint64_t>(-1 - value));
}

bool append_bstr(const std::span<uint8_t> out, size_t* const cursor, const std::span<const uint8_t> bytes) {
    return append_uint(out, cursor, kMajorBytes, bytes.size()) && append_raw(out, cursor, bytes);
}

bool append_tstr(const std::span<uint8_t> out, size_t* const cursor, const std::span<const uint8_t> text) {
    return append_uint(out, cursor, kMajorText, text.size()) && append_raw(out, cursor, text);
}

bool read_u64(
    const std::span<const uint8_t> in,
    size_t* const cursor,
    const uint8_t additional,
    uint64_t* const out_value
) {
    if (cursor == nullptr || out_value == nullptr) {
        return false;
    }
    if (additional <= 23u) {
        *out_value = additional;
        return true;
    }
    if (additional == 24u) {
        if (*cursor >= in.size()) {
            return false;
        }
        *out_value = in[*cursor];
        *cursor += 1u;
        return true;
    }
    if (additional == 25u) {
        if (*cursor + 1u >= in.size()) {
            return false;
        }
        *out_value = (static_cast<uint64_t>(in[*cursor]) << 8) | static_cast<uint64_t>(in[*cursor + 1u]);
        *cursor += 2u;
        return true;
    }
    if (additional == 26u) {
        if (*cursor + 3u >= in.size()) {
            return false;
        }
        *out_value = (static_cast<uint64_t>(in[*cursor]) << 24) | (static_cast<uint64_t>(in[*cursor + 1u]) << 16) |
                     (static_cast<uint64_t>(in[*cursor + 2u]) << 8) | static_cast<uint64_t>(in[*cursor + 3u]);
        *cursor += 4u;
        return true;
    }
    return false;
}

bool read_head(
    const std::span<const uint8_t> in,
    size_t* const cursor,
    uint8_t* const out_major,
    uint8_t* const out_additional
) {
    if (cursor == nullptr || out_major == nullptr || out_additional == nullptr || *cursor >= in.size()) {
        return false;
    }
    const uint8_t head = in[*cursor];
    *cursor += 1u;
    *out_major = static_cast<uint8_t>(head >> 5);
    *out_additional = static_cast<uint8_t>(head & 0x1Fu);
    return true;
}

bool read_bstr_view(
    const std::span<const uint8_t> in,
    size_t* const cursor,
    std::span<const uint8_t>* const out_bytes
) {
    if (cursor == nullptr || out_bytes == nullptr) {
        return false;
    }
    uint8_t major = 0u;
    uint8_t additional = 0u;
    if (!read_head(in, cursor, &major, &additional) || major != kMajorBytes) {
        return false;
    }
    uint64_t size = 0u;
    if (!read_u64(in, cursor, additional, &size) || size > in.size() || *cursor + size > in.size()) {
        return false;
    }
    *out_bytes = in.subspan(*cursor, static_cast<size_t>(size));
    *cursor += static_cast<size_t>(size);
    return true;
}

bool skip_empty_map(const std::span<const uint8_t> in, size_t* const cursor) {
    uint8_t major = 0u;
    uint8_t additional = 0u;
    if (!read_head(in, cursor, &major, &additional) || major != kMajorMap) {
        return false;
    }
    uint64_t len = 0u;
    return read_u64(in, cursor, additional, &len) && len == 0u;
}

bool decode_protected_headers(const std::span<const uint8_t> bytes, CoseSign1View* const out_view) {
    if (out_view == nullptr) {
        return false;
    }

    size_t cursor = 0u;
    uint8_t major = 0u;
    uint8_t additional = 0u;
    if (!read_head(bytes, &cursor, &major, &additional) || major != kMajorMap) {
        return false;
    }

    uint64_t entry_count = 0u;
    if (!read_u64(bytes, &cursor, additional, &entry_count) || entry_count < 2u || entry_count > 6u) {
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

    for (uint64_t i = 0u; i < entry_count; ++i) {
        if (!read_head(bytes, &cursor, &major, &additional) || major != kMajorUnsigned) {
            return false;
        }
        uint64_t label = 0u;
        if (!read_u64(bytes, &cursor, additional, &label)) {
            return false;
        }

        switch (label) {
            case kCoseHeaderAlg: {
                if (seen_alg || !read_head(bytes, &cursor, &major, &additional) || major != kMajorNegative) {
                    return false;
                }
                uint64_t encoded = 0u;
                if (!read_u64(bytes, &cursor, additional, &encoded) || static_cast<int64_t>(-1 - encoded) != kCoseAlgEdDSA) {
                    return false;
                }
                seen_alg = true;
                break;
            }
            case kCoseHeaderContentType: {
                if (seen_content_format || !read_head(bytes, &cursor, &major, &additional) || major != kMajorUnsigned) {
                    return false;
                }
                uint64_t cf = 0u;
                if (!read_u64(bytes, &cursor, additional, &cf) || cf > 0xFFFFu) {
                    return false;
                }
                out_view->has_content_format = true;
                out_view->content_format = static_cast<uint16_t>(cf);
                seen_content_format = true;
                break;
            }
            case kCoseHeaderKid: {
                if (seen_kid || !read_bstr_view(bytes, &cursor, &out_view->key_id) || out_view->key_id.empty()) {
                    return false;
                }
                seen_kid = true;
                break;
            }
            case kPacketRfHeaderNonce: {
                if (seen_nonce || !read_bstr_view(bytes, &cursor, &out_view->nonce) || out_view->nonce.size() != kPacketRfNonceSize) {
                    return false;
                }
                seen_nonce = true;
                break;
            }
            case kPacketRfHeaderBootstrapCode: {
                if (seen_bootstrap_code || !read_head(bytes, &cursor, &major, &additional) || major != kMajorUnsigned) {
                    return false;
                }
                uint64_t code = 0u;
                if (!read_u64(bytes, &cursor, additional, &code) || code > 15u) {
                    return false;
                }
                out_view->has_bootstrap_code = true;
                out_view->bootstrap_code = static_cast<uint8_t>(code);
                seen_bootstrap_code = true;
                break;
            }
            case kPacketRfHeaderBootstrapKey: {
                if (seen_bootstrap_key || !read_bstr_view(bytes, &cursor, &out_view->bootstrap_key) ||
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

    return cursor == bytes.size() && seen_alg && seen_kid;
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
    const uint64_t entry_count = 2u +
        (has_content_format ? 1u : 0u) +
        (!auth_headers.nonce.empty() ? 1u : 0u) +
        (auth_headers.has_bootstrap_code ? 1u : 0u) +
        (!auth_headers.bootstrap_key.empty() ? 1u : 0u);
    size_t used = 0u;
    if (!append_uint(out_buffer, &used, kMajorMap, entry_count) ||
        !append_uint(out_buffer, &used, kMajorUnsigned, kCoseHeaderAlg) ||
        !append_negative_i64(out_buffer, &used, kCoseAlgEdDSA)) {
        return false;
    }
    if (has_content_format &&
        (!append_uint(out_buffer, &used, kMajorUnsigned, kCoseHeaderContentType) ||
         !append_uint(out_buffer, &used, kMajorUnsigned, content_format))) {
        return false;
    }
    if (!append_uint(out_buffer, &used, kMajorUnsigned, kCoseHeaderKid) || !append_bstr(out_buffer, &used, key_id)) {
        return false;
    }
    if (!auth_headers.nonce.empty() &&
        (!append_uint(out_buffer, &used, kMajorUnsigned, kPacketRfHeaderNonce) ||
         !append_bstr(out_buffer, &used, auth_headers.nonce))) {
        return false;
    }
    if (auth_headers.has_bootstrap_code &&
        (!append_uint(out_buffer, &used, kMajorUnsigned, kPacketRfHeaderBootstrapCode) ||
         !append_uint(out_buffer, &used, kMajorUnsigned, auth_headers.bootstrap_code))) {
        return false;
    }
    if (!auth_headers.bootstrap_key.empty() &&
        (!append_uint(out_buffer, &used, kMajorUnsigned, kPacketRfHeaderBootstrapKey) ||
         !append_bstr(out_buffer, &used, auth_headers.bootstrap_key))) {
        return false;
    }
    *out_bytes = out_buffer.first(used);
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
    size_t used = 0u;
    constexpr std::array<uint8_t, 10> kSignature1 = {'S', 'i', 'g', 'n', 'a', 't', 'u', 'r', 'e', '1'};
    if (!append_uint(scratch, &used, kMajorArray, 4u) || !append_tstr(scratch, &used, kSignature1) ||
        !append_bstr(scratch, &used, protected_headers) || !append_bstr(scratch, &used, {}) ||
        !append_bstr(scratch, &used, payload)) {
        return false;
    }
    *out_bytes = scratch.first(used);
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

    size_t used = 0u;
    if (!append_uint(out_buffer, &used, kMajorArray, 4u) || !append_bstr(out_buffer, &used, protected_headers) ||
        !append_uint(out_buffer, &used, kMajorMap, 0u) || !append_bstr(out_buffer, &used, payload) ||
        !append_bstr(out_buffer, &used, signature)) {
        return false;
    }
    *out_bytes = out_buffer.first(used);
    return true;
}

bool cose_sign1_decode_view(const std::span<const uint8_t> bytes, CoseSign1View* const out_view) {
    if (out_view == nullptr) {
        return false;
    }
    *out_view = CoseSign1View{};

    size_t cursor = 0u;
    uint8_t major = 0u;
    uint8_t additional = 0u;
    if (!read_head(bytes, &cursor, &major, &additional) || major != kMajorArray || additional != 4u) {
        return false;
    }
    if (!read_bstr_view(bytes, &cursor, &out_view->protected_headers) || !skip_empty_map(bytes, &cursor) ||
        !read_bstr_view(bytes, &cursor, &out_view->payload) || !read_bstr_view(bytes, &cursor, &out_view->signature) ||
        out_view->signature.size() != kSignatureSize || cursor != bytes.size()) {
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

    size_t used = 0u;
    if (!append_uint(tx_buffer, &used, kMajorArray, 4u) || !append_bstr(tx_buffer, &used, protected_headers) ||
        !append_uint(tx_buffer, &used, kMajorMap, 0u) || !append_uint(tx_buffer, &used, kMajorBytes, payload.size())) {
        return false;
    }
    used += payload.size();
    if (!append_bstr(tx_buffer, &used, signature)) {
        return false;
    }

    *out_bytes = tx_buffer.first(used);
    return true;
}

}  // namespace prf::cose
