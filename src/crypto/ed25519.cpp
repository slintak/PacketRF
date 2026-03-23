#include "crypto/ed25519.hpp"

#include <cstring>

extern "C" {
#include "monocypher-ed25519.h"
#include "monocypher.h"
}

namespace prf::crypto {

bool Ed25519::key_pair_from_seed(const Ed25519Seed& seed, DeviceKeyPair* const out_key_pair) {
    if (out_key_pair == nullptr) {
        return false;
    }
    Ed25519Seed mutable_seed = seed;
    crypto_ed25519_key_pair(out_key_pair->secret_key.data(), out_key_pair->public_key.data(), mutable_seed.data());
    crypto_wipe(mutable_seed.data(), mutable_seed.size());
    return true;
}

bool Ed25519::key_pair(IRandomSource& random, DeviceKeyPair* const out_key_pair) {
    if (out_key_pair == nullptr) {
        return false;
    }
    Ed25519Seed seed{};
    if (!random.fill(seed.data(), seed.size())) {
        return false;
    }
    const bool ok = key_pair_from_seed(seed, out_key_pair);
    crypto_wipe(seed.data(), seed.size());
    return ok;
}

bool Ed25519::sign(
    const Ed25519SecretKey& secret_key,
    const uint8_t* const message,
    const size_t message_size,
    Ed25519Signature* const out_signature
) {
    if (out_signature == nullptr || (message == nullptr && message_size != 0u)) {
        return false;
    }
    crypto_ed25519_sign(out_signature->data(), secret_key.data(), message, message_size);
    return true;
}

bool Ed25519::verify(
    const Ed25519PublicKey& public_key,
    const uint8_t* const message,
    const size_t message_size,
    const Ed25519Signature& signature
) {
    if (message == nullptr && message_size != 0u) {
        return false;
    }
    return crypto_ed25519_check(signature.data(), public_key.data(), message, message_size) == 0;
}

bool Ed25519::key_id(const Ed25519PublicKey& public_key, KeyId* const out_key_id) {
    if (out_key_id == nullptr) {
        return false;
    }
    crypto_blake2b(out_key_id->data(), out_key_id->size(), public_key.data(), public_key.size());
    return true;
}

}  // namespace prf::crypto
