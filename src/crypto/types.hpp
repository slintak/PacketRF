#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace prf::crypto {

/// Ed25519 public key size in bytes.
inline constexpr size_t kEd25519PublicKeySize = 32u;
/// Ed25519 expanded secret key size in bytes.
inline constexpr size_t kEd25519SecretKeySize = 64u;
/// Ed25519 detached signature size in bytes.
inline constexpr size_t kEd25519SignatureSize = 64u;
/// Ed25519 seed size in bytes.
inline constexpr size_t kEd25519SeedSize = 32u;
/// BLAKE2b-128 key fingerprint size in bytes.
inline constexpr size_t kKeyIdSize = 16u;

using Ed25519PublicKey = std::array<uint8_t, kEd25519PublicKeySize>;
using Ed25519SecretKey = std::array<uint8_t, kEd25519SecretKeySize>;
using Ed25519Signature = std::array<uint8_t, kEd25519SignatureSize>;
using Ed25519Seed = std::array<uint8_t, kEd25519SeedSize>;
using KeyId = std::array<uint8_t, kKeyIdSize>;

/// Bitmask flags attached to one stored public key entry.
enum class KeyFlags : uint32_t {
    NONE = 0u,
    TRUSTED = 1u << 0,
    ADMIN = 1u << 1,
    NPR_PEER = 1u << 2,
    ALL = TRUSTED | ADMIN | NPR_PEER,
};

constexpr KeyFlags operator|(const KeyFlags lhs, const KeyFlags rhs) {
    return static_cast<KeyFlags>(static_cast<uint32_t>(lhs) | static_cast<uint32_t>(rhs));
}

constexpr KeyFlags operator&(const KeyFlags lhs, const KeyFlags rhs) {
    return static_cast<KeyFlags>(static_cast<uint32_t>(lhs) & static_cast<uint32_t>(rhs));
}

constexpr KeyFlags operator~(const KeyFlags value) {
    return static_cast<KeyFlags>(~static_cast<uint32_t>(value));
}

constexpr KeyFlags& operator|=(KeyFlags& lhs, const KeyFlags rhs) {
    lhs = lhs | rhs;
    return lhs;
}

constexpr KeyFlags& operator&=(KeyFlags& lhs, const KeyFlags rhs) {
    lhs = lhs & rhs;
    return lhs;
}

constexpr bool has_flag(const KeyFlags value, const KeyFlags flag) {
    return (value & flag) == flag;
}

/// Device identity key pair used for control-interface signatures.
struct DeviceKeyPair final {
    Ed25519SecretKey secret_key{};
    Ed25519PublicKey public_key{};
};

}  // namespace prf::crypto
