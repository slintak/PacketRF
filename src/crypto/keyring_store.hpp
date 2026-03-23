#pragma once

#include <memory>
#include <span>
#include <vector>

#include "config/backend.hpp"
#include "config/spin_mutex.hpp"
#include "crypto/types.hpp"

namespace prf::crypto {

struct TrustedKeyRecord final {
    /// Deterministic key identifier derived from `public_key`.
    KeyId key_id{};
    /// Stored Ed25519 public key.
    Ed25519PublicKey public_key{};
    /// Bitmask of `KeyFlags`.
    KeyFlags flags = KeyFlags::NONE;
};

/// Persistent keyring store backed by config filesystem backend.
///
/// The keyring stores trusted public keys and per-key flags used by authorization
/// logic. Mutating methods are persisted atomically by backend write semantics.
class KeyringStore final {
public:
    using TrustedKeyVisitor = bool (*)(const TrustedKeyRecord& record, void* user_ctx);

    struct Paths final {
        const char* keyring_file = "keyring.cbor";
    };

    /// Creates keyring store with default file names.
    explicit KeyringStore(std::shared_ptr<prf::config::IConfigBackend> backend);
    /// Creates keyring store with explicit file paths.
    KeyringStore(std::shared_ptr<prf::config::IConfigBackend> backend, Paths paths);

    /// Iterates trusted-key records without materializing a temporary copy.
    bool for_each(TrustedKeyVisitor visitor, void* user_ctx, size_t* out_count = nullptr) const;
    /// Adds one trusted key. Fails on duplicate key id.
    bool add(const Ed25519PublicKey& public_key, KeyFlags flags, KeyId* out_key_id);
    /// Removes one trusted key by key id.
    bool remove(std::span<const uint8_t> key_id);
    /// Updates selected flag bits for one trusted key.
    bool update_flags(std::span<const uint8_t> key_id, KeyFlags mask, KeyFlags values);
    /// Returns stored public key for one key id.
    bool public_key(std::span<const uint8_t> key_id, Ed25519PublicKey* out_public_key) const;
    /// Returns true when key id is present and has admin flag.
    bool is_admin_key(std::span<const uint8_t> key_id) const;
    /// Returns true when any stored key is both trusted and admin.
    bool has_admin_trusted_key() const;

private:
    bool ensure_loaded_locked() const;
    bool commit_locked();
    static bool key_id_from_span(std::span<const uint8_t> in, KeyId* out_key_id);

    std::shared_ptr<prf::config::IConfigBackend> backend_{};
    Paths paths_{};

    mutable prf::config::SpinMutex mutex_{};
    mutable bool loaded_ = false;
    mutable std::vector<TrustedKeyRecord> records_{};
};

}  // namespace prf::crypto
