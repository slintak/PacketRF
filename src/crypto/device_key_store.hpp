#pragma once

#include <memory>
#include <span>

#include "config/backend.hpp"
#include "crypto/random_source.hpp"
#include "crypto/types.hpp"

namespace prf::crypto {

/// Persistent device key store.
///
/// The store keeps device identity key material in backend files. When key
/// files are missing on first boot, a new key pair is generated and persisted.
class DeviceKeyStore final {
public:
    /// File names inside backend root directory.
    struct Paths final {
        const char* secret_key_file = "device_sk.bin";
        const char* public_key_file = "device_pk.bin";
    };

    /// Creates device-key store with default backend file paths.
    DeviceKeyStore(std::shared_ptr<prf::config::IConfigBackend> backend, IRandomSource& random);
    /// Creates device-key store with explicit backend file paths.
    DeviceKeyStore(std::shared_ptr<prf::config::IConfigBackend> backend, IRandomSource& random, Paths paths);

    /// Ensures key pair is present. Generates and stores a new pair when missing.
    bool ensure_initialized();

    /// Reads currently persisted public key.
    bool public_key(Ed25519PublicKey* out_public_key) const;
    /// Reads persisted public key and derives deterministic key identifier.
    bool key_id(KeyId* out_key_id) const;
    /// Signs message bytes with device private key.
    bool sign(std::span<const uint8_t> message, Ed25519Signature* out_signature) const;

private:
    bool read_secret_key(Ed25519SecretKey* out_secret_key) const;
    bool read_public_key(Ed25519PublicKey* out_public_key) const;
    bool write_secret_key(const Ed25519SecretKey& secret_key);
    bool write_public_key(const Ed25519PublicKey& public_key);

    std::shared_ptr<prf::config::IConfigBackend> backend_{};
    IRandomSource* random_ = nullptr;
    Paths paths_{};
};

}  // namespace prf::crypto
