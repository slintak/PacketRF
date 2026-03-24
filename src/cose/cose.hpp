#pragma once

#include <cstdint>
#include <span>

#include "crypto/key_service.hpp"

namespace prf::cose {

using prf::crypto::Ed25519PublicKey;
using prf::crypto::Ed25519Signature;
using prf::crypto::IKeyService;
using prf::crypto::KeyId;

inline constexpr int64_t kCoseAlgEdDSA = -8;
inline constexpr uint16_t kCoseSign1ContentFormat = 18u;
inline constexpr uint64_t kPacketRfHeaderNonce = 1001u;
inline constexpr uint64_t kPacketRfHeaderBootstrapCode = 1002u;
inline constexpr uint64_t kPacketRfHeaderBootstrapKey = 1003u;
inline constexpr size_t kPacketRfNonceSize = 12u;

/// Borrowed view of one decoded COSE_Sign1 message.
///
/// All byte spans point into original message buffer passed to decode/verify.
struct CoseSign1View final {
    std::span<const uint8_t> protected_headers{};
    std::span<const uint8_t> payload{};
    std::span<const uint8_t> signature{};
    std::span<const uint8_t> key_id{};
    std::span<const uint8_t> nonce{};
    std::span<const uint8_t> bootstrap_key{};
    bool has_bootstrap_code = false;
    uint8_t bootstrap_code = 0u;
    bool has_content_format = false;
    uint16_t content_format = 0u;
};

/// Optional PacketRF auth metadata carried in protected COSE headers.
struct PacketRfAuthHeadersView final {
    std::span<const uint8_t> nonce{};
    bool has_bootstrap_code = false;
    uint8_t bootstrap_code = 0u;
    std::span<const uint8_t> bootstrap_key{};
};

/// Builds COSE Sig_structure bytes for COSE_Sign1 into caller scratch.
///
/// On success, `out_bytes` points into `scratch`.
bool cose_sign1_tbs_into(
    std::span<const uint8_t> protected_headers,
    std::span<const uint8_t> payload,
    std::span<uint8_t> scratch,
    std::span<const uint8_t>* out_bytes
);

/// Encodes minimal COSE_Sign1 directly into caller buffer.
///
/// On success, `out_bytes` points into `out_buffer`.
/// Decodes PacketRF COSE_Sign1 profile used by firmware.
///
/// Supported protected headers are limited to `alg`, `kid`, and optional
/// `content-format`. Duplicate labels, unknown protected labels, non-empty
/// unprotected maps, and `nil` payloads are rejected.
bool cose_sign1_decode_view(std::span<const uint8_t> bytes, CoseSign1View* out_view);

/// Verifies one COSE_Sign1 message against trusted keys using caller scratch for TBS.
///
/// Decoding still succeeds with `out_verified=false` when `key_service` is
/// null or key is unknown; malformed COSE returns false.
bool cose_sign1_verify_view(
    std::span<const uint8_t> bytes,
    const IKeyService* key_service,
    std::span<uint8_t> scratch,
    CoseSign1View* out_view,
    bool* out_verified
);

/// Verifies one COSE_Sign1 message against an explicit public key.
bool cose_sign1_verify_with_public_key_view(
    std::span<const uint8_t> bytes,
    const Ed25519PublicKey& public_key,
    std::span<uint8_t> scratch,
    CoseSign1View* out_view,
    bool* out_verified
);

/// Signs one payload with device identity key and wraps it directly into caller TX buffer.
///
/// Supports in-place signing when payload already resides in `tx_buffer`.
bool cose_sign1_sign_into(
    const IKeyService& key_service,
    std::span<uint8_t> tx_buffer,
    std::span<const uint8_t> payload,
    bool has_content_format,
    uint16_t content_format,
    std::span<uint8_t> scratch,
    PacketRfAuthHeadersView auth_headers,
    std::span<const uint8_t>* out_bytes
);

/// Encodes minimal COSE_Sign1 directly into caller buffer with PacketRF auth headers.
bool cose_sign1_encode_into(
    std::span<const uint8_t> payload,
    std::span<const uint8_t> key_id,
    bool has_content_format,
    uint16_t content_format,
    const Ed25519Signature& signature,
    std::span<uint8_t> out_buffer,
    PacketRfAuthHeadersView auth_headers,
    std::span<const uint8_t>* out_bytes
);

}  // namespace prf::cose
