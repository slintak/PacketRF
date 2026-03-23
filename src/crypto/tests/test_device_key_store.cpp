#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "config/backend.hpp"
#include "crypto/device_key_store.hpp"

namespace {

class FakeRandomSource final : public prf::crypto::IRandomSource {
public:
    bool fill(uint8_t* const out, const size_t size) override {
        if (out == nullptr) {
            return false;
        }
        for (size_t i = 0; i < size; ++i) {
            out[i] = static_cast<uint8_t>((counter_ + i) & 0xFFu);
        }
        counter_ = static_cast<uint8_t>(counter_ + 1u);
        return true;
    }

private:
    uint8_t counter_ = 0u;
};

class FakeBackend final : public prf::config::IConfigBackend {
public:
    prf::config::ConfigReadStatus read_file(std::string_view relative_path, std::vector<uint8_t>* out_bytes) override {
        if (out_bytes == nullptr) {
            return prf::config::ConfigReadStatus::Error;
        }
        const auto it = files_.find(std::string(relative_path));
        if (it == files_.end()) {
            return prf::config::ConfigReadStatus::NotFound;
        }
        *out_bytes = it->second;
        return prf::config::ConfigReadStatus::Ok;
    }

    bool write_file_atomic(std::string_view relative_path, const std::vector<uint8_t>& bytes) override {
        files_[std::string(relative_path)] = bytes;
        ++write_count_;
        return true;
    }

    bool remove_file(std::string_view relative_path) override {
        files_.erase(std::string(relative_path));
        return true;
    }

    bool has_file(const std::string& path) const {
        return files_.find(path) != files_.end();
    }

    size_t file_size(const std::string& path) const {
        const auto it = files_.find(path);
        if (it == files_.end()) {
            return 0u;
        }
        return it->second.size();
    }

    uint32_t write_count() const {
        return write_count_;
    }

private:
    std::unordered_map<std::string, std::vector<uint8_t>> files_{};
    uint32_t write_count_ = 0u;
};

}  // namespace

TEST_CASE("device key store generates keys on first init", "[crypto][keystore]") {
    auto backend = std::make_shared<FakeBackend>();
    FakeRandomSource random{};

    prf::crypto::DeviceKeyStore::Paths paths{};
    paths.secret_key_file = "sec/device_sk.bin";
    paths.public_key_file = "sec/device_pk.bin";

    prf::crypto::DeviceKeyStore store(backend, random, paths);
    REQUIRE(store.ensure_initialized());

    REQUIRE(backend->has_file("sec/device_sk.bin"));
    REQUIRE(backend->has_file("sec/device_pk.bin"));
    REQUIRE(backend->file_size("sec/device_sk.bin") == prf::crypto::kEd25519SecretKeySize);
    REQUIRE(backend->file_size("sec/device_pk.bin") == prf::crypto::kEd25519PublicKeySize);

    prf::crypto::Ed25519PublicKey public_key{};
    REQUIRE(store.public_key(&public_key));
}

TEST_CASE("device key store is idempotent when keys already exist", "[crypto][keystore]") {
    auto backend = std::make_shared<FakeBackend>();
    FakeRandomSource random{};

    prf::crypto::DeviceKeyStore store(backend, random);
    REQUIRE(store.ensure_initialized());
    const uint32_t writes_after_first = backend->write_count();

    REQUIRE(store.ensure_initialized());
    REQUIRE(backend->write_count() == writes_after_first);
}
