#pragma once

#include <cstddef>
#include <cstdint>

#include "crypto/random_source.hpp"
#include "crypto/types.hpp"

namespace prf::crypto {

/// Ed25519 helper facade over Monocypher.
///
/// This wrapper keeps third-party API usage localized and exposes stable,
/// project-local types.
class Ed25519 final {
public:
    /// Generates key pair from 32-byte seed.
    static bool key_pair_from_seed(const Ed25519Seed& seed, DeviceKeyPair* out_key_pair);

    /// Generates key pair with provided entropy source.
    static bool key_pair(IRandomSource& random, DeviceKeyPair* out_key_pair);

    /// Creates detached signature of message bytes.
    static bool sign(
        const Ed25519SecretKey& secret_key,
        const uint8_t* message,
        size_t message_size,
        Ed25519Signature* out_signature
    );

    /// Verifies detached signature of message bytes.
    static bool verify(
        const Ed25519PublicKey& public_key,
        const uint8_t* message,
        size_t message_size,
        const Ed25519Signature& signature
    );

    /// Computes 16-byte BLAKE2b fingerprint for public key.
    static bool key_id(const Ed25519PublicKey& public_key, KeyId* out_key_id);
};

}  // namespace prf::crypto
