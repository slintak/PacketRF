#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "config/backend.hpp"
#include "crypto/keyring_store.hpp"

namespace {

class InMemoryBackend final : public prf::config::IConfigBackend {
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
        return true;
    }

    bool remove_file(std::string_view relative_path) override {
        files_.erase(std::string(relative_path));
        return true;
    }

private:
    std::map<std::string, std::vector<uint8_t>> files_{};
};

bool collect_record(const prf::crypto::TrustedKeyRecord& record, void* const user_ctx) {
    auto* const out = static_cast<std::vector<prf::crypto::TrustedKeyRecord>*>(user_ctx);
    if (out == nullptr) {
        return false;
    }
    out->push_back(record);
    return true;
}

std::vector<prf::crypto::TrustedKeyRecord> list_records(const prf::crypto::KeyringStore& store) {
    std::vector<prf::crypto::TrustedKeyRecord> out{};
    REQUIRE(store.for_each(&collect_record, &out));
    return out;
}

}  // namespace

TEST_CASE("keyring_store_add_list_remove_roundtrip", "[crypto][keyring]") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::crypto::KeyringStore store(backend);

    prf::crypto::Ed25519PublicKey public_key{};
    for (size_t i = 0; i < public_key.size(); ++i) {
        public_key[i] = static_cast<uint8_t>(i + 11u);
    }

    prf::crypto::KeyId key_id{};
    REQUIRE(store.add(public_key, prf::crypto::KeyFlags::TRUSTED | prf::crypto::KeyFlags::ADMIN, &key_id));
    CHECK(store.is_admin_key(key_id));

    std::vector<prf::crypto::TrustedKeyRecord> records = list_records(store);
    REQUIRE(records.size() == 1u);
    CHECK(records[0].key_id == key_id);
    CHECK(prf::crypto::has_flag(records[0].flags, prf::crypto::KeyFlags::TRUSTED));
    CHECK(prf::crypto::has_flag(records[0].flags, prf::crypto::KeyFlags::ADMIN));

    REQUIRE(
        store.update_flags(
            key_id,
            prf::crypto::KeyFlags::ALL,
            prf::crypto::KeyFlags::NPR_PEER
        )
    );
    CHECK_FALSE(store.is_admin_key(key_id));

    records = list_records(store);
    REQUIRE(records.size() == 1u);
    CHECK_FALSE(prf::crypto::has_flag(records[0].flags, prf::crypto::KeyFlags::TRUSTED));
    CHECK_FALSE(prf::crypto::has_flag(records[0].flags, prf::crypto::KeyFlags::ADMIN));
    CHECK(prf::crypto::has_flag(records[0].flags, prf::crypto::KeyFlags::NPR_PEER));

    REQUIRE(store.remove(key_id));
    records = list_records(store);
    CHECK(records.empty());
}

TEST_CASE("keyring_store_rejects_duplicate_key", "[crypto][keyring]") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::crypto::KeyringStore store(backend);

    prf::crypto::Ed25519PublicKey public_key{};
    for (size_t i = 0; i < public_key.size(); ++i) {
        public_key[i] = static_cast<uint8_t>(0xA0u + i);
    }

    REQUIRE(store.add(public_key, prf::crypto::KeyFlags::NONE, nullptr));
    CHECK_FALSE(store.add(public_key, prf::crypto::KeyFlags::ALL, nullptr));
}
