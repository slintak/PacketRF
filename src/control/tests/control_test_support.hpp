#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "control/control_services.hpp"
#include "control/limits.hpp"
#include "control/protocol/wire_format.hpp"
#include "cose/cose.hpp"
#include "crypto/ed25519.hpp"
#include "crypto/key_service.hpp"
#include "tinycbor_test_utils.hpp"

namespace prf::control::test {
namespace {
}  // namespace

class FakeClock final : public prf::control::IClock {
public:
    explicit FakeClock(const uint64_t now = 0u) : now_(now) {}

    uint64_t unix_time_seconds() const override { return now_; }
    void set_now(const uint64_t now) { now_ = now; }

private:
    uint64_t now_ = 0u;
};

class FakeDeviceIdentity final : public prf::control::IDeviceIdentity {
public:
    explicit FakeDeviceIdentity(const std::array<uint8_t, 8>& id = {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u}) : id_(id) {}

    bool read_unique_id_8(std::array<uint8_t, 8>* const out_id) const override {
        if (out_id == nullptr) {
            return false;
        }
        *out_id = id_;
        return true;
    }

private:
    std::array<uint8_t, 8> id_{};
};

class FakeNonceSource final : public prf::control::IManagementNonceSource {
public:
    FakeNonceSource() {
        for (size_t i = 0; i < snapshot_.nonce.size(); ++i) {
            snapshot_.nonce[i] = static_cast<uint8_t>(0xA0u + i);
        }
        for (size_t i = 0; i < snapshot_.boot_id.size(); ++i) {
            snapshot_.boot_id[i] = static_cast<uint8_t>(0xC0u + i);
        }
        snapshot_.valid_for_s = 300u;
        snapshot_.rotation_period_s = 300u;
    }

    bool snapshot(prf::control::NonceSnapshot* const out_snapshot) const override {
        if (out_snapshot == nullptr) {
            return false;
        }
        *out_snapshot = snapshot_;
        return true;
    }

    bool matches_current(std::span<const uint8_t> nonce) const override {
        return nonce.size() == snapshot_.nonce.size() && std::equal(nonce.begin(), nonce.end(), snapshot_.nonce.begin());
    }

    std::span<const uint8_t> nonce() const { return std::span<const uint8_t>(snapshot_.nonce.data(), snapshot_.nonce.size()); }

private:
    prf::control::NonceSnapshot snapshot_{};
};

class FakeKeyService final : public prf::crypto::IKeyService {
public:
    explicit FakeKeyService(const uint8_t admin_seed_base = 0xB0u, const bool admin_key_is_admin = false)
        : admin_key_is_admin_(admin_key_is_admin) {
        prf::crypto::Ed25519Seed device_seed{};
        for (size_t i = 0; i < device_seed.size(); ++i) {
            device_seed[i] = static_cast<uint8_t>(0x10u + i);
        }
        REQUIRE(prf::crypto::Ed25519::key_pair_from_seed(device_seed, &device_keys_));
        device_public_key_ = device_keys_.public_key;
        REQUIRE(prf::crypto::Ed25519::key_id(device_public_key_, &device_key_id_));

        prf::crypto::Ed25519Seed admin_seed{};
        for (size_t i = 0; i < admin_seed.size(); ++i) {
            admin_seed[i] = static_cast<uint8_t>(admin_seed_base + i);
        }
        REQUIRE(prf::crypto::Ed25519::key_pair_from_seed(admin_seed, &admin_keys_));
        REQUIRE(prf::crypto::Ed25519::key_id(admin_keys_.public_key, &admin_key_id_));
    }

    bool device_identity(prf::crypto::Ed25519PublicKey* out_public_key, prf::crypto::KeyId* out_key_id) const override {
        if (out_public_key == nullptr || out_key_id == nullptr) {
            return false;
        }
        *out_public_key = device_public_key_;
        *out_key_id = device_key_id_;
        return true;
    }

    bool sign(std::span<const uint8_t> message, prf::crypto::Ed25519Signature* const out_signature) const override {
        if (out_signature == nullptr) {
            return false;
        }
        return prf::crypto::Ed25519::sign(device_keys_.secret_key, message.data(), message.size(), out_signature);
    }

    bool verify(
        std::span<const uint8_t> message,
        const prf::crypto::Ed25519Signature& signature,
        std::span<const uint8_t> key_id
    ) const override {
        if (key_id.size() == admin_key_id_.size() && std::equal(key_id.begin(), key_id.end(), admin_key_id_.begin())) {
            return prf::crypto::Ed25519::verify(admin_keys_.public_key, message.data(), message.size(), signature);
        }
        if (key_id.size() == device_key_id_.size() && std::equal(key_id.begin(), key_id.end(), device_key_id_.begin())) {
            return prf::crypto::Ed25519::verify(device_public_key_, message.data(), message.size(), signature);
        }
        return false;
    }

    bool for_each_trusted_key(
        const TrustedKeyVisitor visitor,
        void* const user_ctx,
        size_t* const out_count
    ) const override {
        if (visitor == nullptr) {
            return false;
        }
        size_t count = 0u;
        for (const auto& record : records_) {
            if (!visitor(record, user_ctx)) {
                return false;
            }
            ++count;
        }
        if (out_count != nullptr) {
            *out_count = count;
        }
        return true;
    }

    bool add_trusted_key(
        const prf::crypto::Ed25519PublicKey& public_key,
        const prf::crypto::KeyFlags flags,
        prf::crypto::KeyId* out_key_id
    ) override {
        prf::crypto::TrustedKeyRecord rec{};
        rec.public_key = public_key;
        rec.flags = flags;
        if (!prf::crypto::Ed25519::key_id(public_key, &rec.key_id)) {
            return false;
        }
        for (const auto& existing : records_) {
            if (existing.key_id == rec.key_id) {
                return false;
            }
        }
        records_.push_back(rec);
        if (out_key_id != nullptr) {
            *out_key_id = rec.key_id;
        }
        return true;
    }

    bool remove_trusted_key(std::span<const uint8_t> key_id) override {
        if (key_id.size() != prf::crypto::kKeyIdSize) {
            return false;
        }
        for (auto it = records_.begin(); it != records_.end(); ++it) {
            if (std::equal(it->key_id.begin(), it->key_id.end(), key_id.begin())) {
                records_.erase(it);
                return true;
            }
        }
        return false;
    }

    bool update_trusted_key_flags(
        std::span<const uint8_t> key_id,
        const prf::crypto::KeyFlags mask,
        const prf::crypto::KeyFlags values
    ) override {
        if (key_id.size() != prf::crypto::kKeyIdSize) {
            return false;
        }
        for (auto& rec : records_) {
            if (!std::equal(rec.key_id.begin(), rec.key_id.end(), key_id.begin())) {
                continue;
            }
            rec.flags = static_cast<prf::crypto::KeyFlags>(
                (static_cast<uint32_t>(rec.flags) & ~static_cast<uint32_t>(mask)) |
                static_cast<uint32_t>(values & mask)
            );
            return true;
        }
        return false;
    }

    bool is_admin_key(std::span<const uint8_t> key_id) const override {
        if (key_id.size() != prf::crypto::kKeyIdSize) {
            return false;
        }
        if (admin_key_is_admin_ && std::equal(key_id.begin(), key_id.end(), admin_key_id_.begin())) {
            return true;
        }
        for (const auto& rec : records_) {
            if (std::equal(rec.key_id.begin(), rec.key_id.end(), key_id.begin())) {
                return prf::crypto::has_flag(rec.flags, prf::crypto::KeyFlags::TRUSTED) &&
                    prf::crypto::has_flag(rec.flags, prf::crypto::KeyFlags::ADMIN);
            }
        }
        return false;
    }

    bool has_admin_trusted_key() const override {
        if (admin_key_is_admin_) {
            return true;
        }
        for (const auto& rec : records_) {
            if (prf::crypto::has_flag(rec.flags, prf::crypto::KeyFlags::TRUSTED) &&
                prf::crypto::has_flag(rec.flags, prf::crypto::KeyFlags::ADMIN)) {
                return true;
            }
        }
        return false;
    }

    void add_admin_key() { admin_key_is_admin_ = true; }

    std::vector<uint8_t> sign_admin_cose(
        std::span<const uint8_t> payload,
        const uint16_t content_format,
        std::span<const uint8_t> nonce = {}
    ) const {
        prf::test::TestUnsignedMap protected_map{};
        protected_map.emplace_back(1u, prf::test::TestCborValue(static_cast<int64_t>(prf::cose::kCoseAlgEdDSA)));
        protected_map.emplace_back(3u, prf::test::TestCborValue(static_cast<uint64_t>(content_format)));
        protected_map.emplace_back(4u, prf::test::TestCborValue(std::vector<uint8_t>(admin_key_id_.begin(), admin_key_id_.end())));
        if (!nonce.empty()) {
            protected_map.emplace_back(
                prf::cose::kPacketRfHeaderNonce,
                prf::test::TestCborValue(std::vector<uint8_t>(nonce.begin(), nonce.end()))
            );
        }

        std::vector<uint8_t> protected_headers{};
        REQUIRE(prf::test::encode_unsigned_keyed_map_canonical(protected_map, &protected_headers));
        std::array<uint8_t, prf::control::kControlMaxWireBytes + 128u> tbs_storage{};
        std::span<const uint8_t> tbs{};
        REQUIRE(prf::cose::cose_sign1_tbs_into(protected_headers, payload, std::span<uint8_t>(tbs_storage), &tbs));
        prf::crypto::Ed25519Signature signature{};
        REQUIRE(prf::crypto::Ed25519::sign(admin_keys_.secret_key, tbs.data(), tbs.size(), &signature));

        std::array<uint8_t, prf::control::kControlMaxWireBytes> message_storage{};
        std::span<const uint8_t> message{};
        REQUIRE(prf::cose::cose_sign1_encode_into(
            payload,
            admin_key_id_,
            true,
            content_format,
            signature,
            std::span<uint8_t>(message_storage),
            prf::cose::PacketRfAuthHeadersView{.nonce = nonce},
            &message
        ));
        return std::vector<uint8_t>(message.begin(), message.end());
    }

    std::vector<uint8_t> sign_admin_cose_bootstrap(
        std::span<const uint8_t> payload,
        const uint16_t content_format,
        std::span<const uint8_t> nonce,
        const uint8_t bootstrap_code
    ) const {
        prf::test::TestUnsignedMap protected_map{};
        protected_map.emplace_back(1u, prf::test::TestCborValue(static_cast<int64_t>(prf::cose::kCoseAlgEdDSA)));
        protected_map.emplace_back(3u, prf::test::TestCborValue(static_cast<uint64_t>(content_format)));
        protected_map.emplace_back(4u, prf::test::TestCborValue(std::vector<uint8_t>(admin_key_id_.begin(), admin_key_id_.end())));
        protected_map.emplace_back(
            prf::cose::kPacketRfHeaderNonce,
            prf::test::TestCborValue(std::vector<uint8_t>(nonce.begin(), nonce.end()))
        );
        protected_map.emplace_back(prf::cose::kPacketRfHeaderBootstrapCode, prf::test::TestCborValue(static_cast<uint64_t>(bootstrap_code)));
        protected_map.emplace_back(
            prf::cose::kPacketRfHeaderBootstrapKey,
            prf::test::TestCborValue(std::vector<uint8_t>(admin_keys_.public_key.begin(), admin_keys_.public_key.end()))
        );

        std::vector<uint8_t> protected_headers{};
        REQUIRE(prf::test::encode_unsigned_keyed_map_canonical(protected_map, &protected_headers));
        std::array<uint8_t, prf::control::kControlMaxWireBytes + 128u> tbs_storage{};
        std::span<const uint8_t> tbs{};
        REQUIRE(prf::cose::cose_sign1_tbs_into(protected_headers, payload, std::span<uint8_t>(tbs_storage), &tbs));
        prf::crypto::Ed25519Signature signature{};
        REQUIRE(prf::crypto::Ed25519::sign(admin_keys_.secret_key, tbs.data(), tbs.size(), &signature));
        std::array<uint8_t, prf::control::kControlMaxWireBytes> message_storage{};
        std::span<const uint8_t> message{};
        REQUIRE(prf::cose::cose_sign1_encode_into(
            payload,
            admin_key_id_,
            true,
            content_format,
            signature,
            std::span<uint8_t>(message_storage),
            prf::cose::PacketRfAuthHeadersView{
                .nonce = nonce,
                .has_bootstrap_code = true,
                .bootstrap_code = bootstrap_code,
                .bootstrap_key = std::span<const uint8_t>(admin_keys_.public_key.data(), admin_keys_.public_key.size()),
            },
            &message
        ));
        return std::vector<uint8_t>(message.begin(), message.end());
    }

    const prf::crypto::KeyId& admin_key_id() const { return admin_key_id_; }
    const prf::crypto::Ed25519PublicKey& admin_public_key() const { return admin_keys_.public_key; }

private:
    prf::crypto::Ed25519PublicKey device_public_key_{};
    prf::crypto::KeyId device_key_id_{};
    prf::crypto::DeviceKeyPair device_keys_{};
    prf::crypto::DeviceKeyPair admin_keys_{};
    prf::crypto::KeyId admin_key_id_{};
    bool admin_key_is_admin_ = false;
    std::vector<prf::crypto::TrustedKeyRecord> records_{};
};

inline std::vector<uint8_t> extract_payload_from_datagram(
    const std::vector<uint8_t>& datagram,
    uint8_t* const out_code = nullptr
) {
    if (datagram.size() < 4u) {
        return {};
    }
    if (out_code != nullptr) {
        *out_code = datagram[1];
    }
    std::vector<uint8_t> payload{};
    for (size_t i = 4u; i < datagram.size(); ++i) {
        if (datagram[i] == 0xFFu) {
            payload.assign(datagram.begin() + static_cast<std::ptrdiff_t>(i + 1u), datagram.end());
            break;
        }
    }
    return payload;
}

inline bool payload_contains_text(const std::vector<uint8_t>& payload, const std::string_view text) {
    return std::search(payload.begin(), payload.end(), text.begin(), text.end()) != payload.end();
}

}  // namespace prf::control::test
