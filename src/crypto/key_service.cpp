#include "crypto/key_service.hpp"

#include "crypto/ed25519.hpp"

namespace prf::crypto {

bool KeyService::device_identity(Ed25519PublicKey* const out_public_key, KeyId* const out_key_id) const {
    if (out_public_key == nullptr || out_key_id == nullptr) {
        return false;
    }
    if (!device_keys_.public_key(out_public_key)) {
        return false;
    }
    return Ed25519::key_id(*out_public_key, out_key_id);
}

bool KeyService::sign(const std::span<const uint8_t> message, Ed25519Signature* const out_signature) const {
    return device_keys_.sign(message, out_signature);
}

bool KeyService::verify(
    const std::span<const uint8_t> message,
    const Ed25519Signature& signature,
    const std::span<const uint8_t> key_id
) const {
    Ed25519PublicKey public_key{};
    if (!keyring_.public_key(key_id, &public_key)) {
        return false;
    }
    return Ed25519::verify(public_key, message.data(), message.size(), signature);
}

bool KeyService::for_each_trusted_key(
    const TrustedKeyVisitor visitor,
    void* const user_ctx,
    size_t* const out_count
) const {
    return keyring_.for_each(visitor, user_ctx, out_count);
}

bool KeyService::add_trusted_key(
    const Ed25519PublicKey& public_key,
    const KeyFlags flags,
    KeyId* const out_key_id
) {
    return keyring_.add(public_key, flags, out_key_id);
}

bool KeyService::remove_trusted_key(const std::span<const uint8_t> key_id) {
    return keyring_.remove(key_id);
}

bool KeyService::update_trusted_key_flags(
    const std::span<const uint8_t> key_id,
    const KeyFlags mask,
    const KeyFlags values
) {
    return keyring_.update_flags(key_id, mask, values);
}

bool KeyService::is_admin_key(const std::span<const uint8_t> key_id) const {
    return keyring_.is_admin_key(key_id);
}

bool KeyService::has_admin_trusted_key() const {
    return keyring_.has_admin_trusted_key();
}

}  // namespace prf::crypto
