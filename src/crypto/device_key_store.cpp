#include "crypto/device_key_store.hpp"

#include <span>
#include <vector>

#include "crypto/ed25519.hpp"

namespace prf::crypto {

namespace {

template <size_t N>
bool read_exact(
    prf::config::IConfigBackend& backend,
    const char* const path,
    std::array<uint8_t, N>* const out
) {
    if (path == nullptr || out == nullptr) {
        return false;
    }
    std::vector<uint8_t> data{};
    const auto status = backend.read_file(path, &data);
    if (status != prf::config::ConfigReadStatus::Ok || data.size() != N) {
        return false;
    }
    for (size_t i = 0; i < N; ++i) {
        (*out)[i] = data[i];
    }
    return true;
}

template <size_t N>
bool write_exact(
    prf::config::IConfigBackend& backend,
    const char* const path,
    const std::array<uint8_t, N>& data
) {
    if (path == nullptr) {
        return false;
    }
    return backend.write_file_atomic(path, std::vector<uint8_t>(data.begin(), data.end()));
}

}  // namespace

DeviceKeyStore::DeviceKeyStore(std::shared_ptr<prf::config::IConfigBackend> backend, IRandomSource& random)
    : DeviceKeyStore(std::move(backend), random, Paths{}) {}

DeviceKeyStore::DeviceKeyStore(
    std::shared_ptr<prf::config::IConfigBackend> backend,
    IRandomSource& random,
    const Paths paths
)
    : backend_(std::move(backend)), random_(&random), paths_(paths) {}

bool DeviceKeyStore::ensure_initialized() {
    if (backend_ == nullptr || random_ == nullptr) {
        return false;
    }

    Ed25519SecretKey secret_key{};
    Ed25519PublicKey public_key{};
    const bool has_secret = read_secret_key(&secret_key);
    const bool has_public = read_public_key(&public_key);

    if (has_secret && has_public) {
        return true;
    }

    DeviceKeyPair generated{};
    if (!Ed25519::key_pair(*random_, &generated)) {
        return false;
    }

    if (!write_secret_key(generated.secret_key)) {
        return false;
    }
    if (!write_public_key(generated.public_key)) {
        return false;
    }
    return true;
}

bool DeviceKeyStore::public_key(Ed25519PublicKey* const out_public_key) const {
    if (backend_ == nullptr || out_public_key == nullptr) {
        return false;
    }
    return read_public_key(out_public_key);
}

bool DeviceKeyStore::key_id(KeyId* const out_key_id) const {
    if (out_key_id == nullptr) {
        return false;
    }
    Ed25519PublicKey public_key{};
    if (!this->public_key(&public_key)) {
        return false;
    }
    return Ed25519::key_id(public_key, out_key_id);
}

bool DeviceKeyStore::sign(const std::span<const uint8_t> message, Ed25519Signature* const out_signature) const {
    if (backend_ == nullptr || out_signature == nullptr) {
        return false;
    }
    Ed25519SecretKey secret_key{};
    if (!read_secret_key(&secret_key)) {
        return false;
    }
    return Ed25519::sign(secret_key, message.data(), message.size(), out_signature);
}

bool DeviceKeyStore::read_secret_key(Ed25519SecretKey* const out_secret_key) const {
    if (backend_ == nullptr) {
        return false;
    }
    return read_exact(*backend_, paths_.secret_key_file, out_secret_key);
}

bool DeviceKeyStore::read_public_key(Ed25519PublicKey* const out_public_key) const {
    if (backend_ == nullptr) {
        return false;
    }
    return read_exact(*backend_, paths_.public_key_file, out_public_key);
}

bool DeviceKeyStore::write_secret_key(const Ed25519SecretKey& secret_key) {
    if (backend_ == nullptr) {
        return false;
    }
    return write_exact(*backend_, paths_.secret_key_file, secret_key);
}

bool DeviceKeyStore::write_public_key(const Ed25519PublicKey& public_key) {
    if (backend_ == nullptr) {
        return false;
    }
    return write_exact(*backend_, paths_.public_key_file, public_key);
}

}  // namespace prf::crypto
