#pragma once

#include <cstddef>
#include <span>

#include "crypto/device_key_store.hpp"
#include "crypto/keyring_store.hpp"

namespace prf::crypto {

/// Crypto-backed key service used by control interface.
class IKeyService {
public:
    /// Callback used to stream one trusted key record to caller.
    ///
    /// Return false from callback to stop iteration and propagate failure.
    using TrustedKeyVisitor = bool (*)(const TrustedKeyRecord& record, void* user_ctx);

    virtual ~IKeyService() = default;

    /// Returns device public key and its deterministic key identifier.
    virtual bool device_identity(Ed25519PublicKey* out_public_key, KeyId* out_key_id) const = 0;
    /// Signs message bytes with device private key.
    virtual bool sign(std::span<const uint8_t> message, Ed25519Signature* out_signature) const = 0;
    /// Verifies message signature against stored key selected by key id.
    virtual bool verify(std::span<const uint8_t> message, const Ed25519Signature& signature, std::span<const uint8_t> key_id)
        const = 0;
    /// Iterates all trusted keys stored in keyring without intermediate list materialization.
    ///
    /// `out_count` is optional and returns number of emitted records.
    virtual bool for_each_trusted_key(TrustedKeyVisitor visitor, void* user_ctx, size_t* out_count = nullptr) const = 0;
    /// Adds one trusted public key with selected role flags.
    virtual bool add_trusted_key(const Ed25519PublicKey& public_key, KeyFlags flags, KeyId* out_key_id) = 0;
    /// Removes one trusted key selected by key id.
    virtual bool remove_trusted_key(std::span<const uint8_t> key_id) = 0;
    /// Updates role flags for one trusted key.
    virtual bool update_trusted_key_flags(std::span<const uint8_t> key_id, KeyFlags mask, KeyFlags values) = 0;
    /// Returns true when key id exists and has admin flag enabled.
    virtual bool is_admin_key(std::span<const uint8_t> key_id) const = 0;
    /// Returns true when any stored key is both trusted and admin.
    virtual bool has_admin_trusted_key() const = 0;
};

/// Default key service implementation used by control interface.
///
/// This class combines immutable device identity keys from `DeviceKeyStore`
/// with mutable trusted key database from `KeyringStore`.
class KeyService final : public IKeyService {
public:
    /// Creates key service over existing key stores.
    KeyService(DeviceKeyStore& device_keys, KeyringStore& keyring)
        : device_keys_(device_keys), keyring_(keyring) {}

    /// Reads device public identity key and derives its key identifier.
    bool device_identity(Ed25519PublicKey* out_public_key, KeyId* out_key_id) const override;
    /// Signs message bytes with device private key.
    bool sign(std::span<const uint8_t> message, Ed25519Signature* out_signature) const override;
    /// Verifies signature against stored public key selected by key id.
    bool verify(std::span<const uint8_t> message, const Ed25519Signature& signature, std::span<const uint8_t> key_id)
        const override;
    /// Iterates currently trusted keys.
    bool for_each_trusted_key(TrustedKeyVisitor visitor, void* user_ctx, size_t* out_count = nullptr) const override;
    /// Adds new trusted key and persists change to backend.
    bool add_trusted_key(const Ed25519PublicKey& public_key, KeyFlags flags, KeyId* out_key_id) override;
    /// Removes trusted key by key identifier and persists change.
    bool remove_trusted_key(std::span<const uint8_t> key_id) override;
    /// Updates trusted-key role flags and persists change.
    bool update_trusted_key_flags(std::span<const uint8_t> key_id, KeyFlags mask, KeyFlags values) override;
    /// Returns true when key exists and has admin role.
    bool is_admin_key(std::span<const uint8_t> key_id) const override;
    /// Returns true when at least one stored key is trusted and admin.
    bool has_admin_trusted_key() const override;

private:
    DeviceKeyStore& device_keys_;
    KeyringStore& keyring_;
};

}  // namespace prf::crypto
