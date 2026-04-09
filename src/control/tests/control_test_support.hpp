#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "cbor/cbor.hpp"
#include "control/control_services.hpp"
#include "control/limits.hpp"
#include "control/protocol/wire_format.hpp"
#include "cose/cose.hpp"
#include "crypto/ed25519.hpp"
#include "crypto/key_service.hpp"

namespace prf::control::test {
namespace {

inline void append_type_and_length(const uint8_t major, const uint64_t value, std::vector<uint8_t>* const out) {
    if (value <= 23u) {
        out->push_back(static_cast<uint8_t>((major << 5) | static_cast<uint8_t>(value)));
        return;
    }
    if (value <= std::numeric_limits<uint8_t>::max()) {
        out->push_back(static_cast<uint8_t>((major << 5) | 24u));
        out->push_back(static_cast<uint8_t>(value));
        return;
    }
    if (value <= std::numeric_limits<uint16_t>::max()) {
        out->push_back(static_cast<uint8_t>((major << 5) | 25u));
        out->push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
        out->push_back(static_cast<uint8_t>(value & 0xFFu));
        return;
    }
    if (value <= std::numeric_limits<uint32_t>::max()) {
        out->push_back(static_cast<uint8_t>((major << 5) | 26u));
        out->push_back(static_cast<uint8_t>((value >> 24) & 0xFFu));
        out->push_back(static_cast<uint8_t>((value >> 16) & 0xFFu));
        out->push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
        out->push_back(static_cast<uint8_t>(value & 0xFFu));
        return;
    }
    out->push_back(static_cast<uint8_t>((major << 5) | 27u));
    out->push_back(static_cast<uint8_t>((value >> 56) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 48) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 40) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 32) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 24) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 16) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
    out->push_back(static_cast<uint8_t>(value & 0xFFu));
}

inline void append_text(std::string_view value, std::vector<uint8_t>* const out) {
    append_type_and_length(3u, value.size(), out);
    out->insert(out->end(), value.begin(), value.end());
}

inline bool append_scalar_value(const prf::cbor::Value& value, std::vector<uint8_t>* const out) {
    bool b = false;
    int64_t i = 0;
    uint64_t u = 0;
    double d = 0.0;
    std::string s{};
    std::vector<uint8_t> bytes{};

    if (value.as_bool(&b)) {
        out->push_back(static_cast<uint8_t>((7u << 5) | (b ? 21u : 20u)));
        return true;
    }
    if (value.as_int64(&i)) {
        if (i >= 0) {
            append_type_and_length(0u, static_cast<uint64_t>(i), out);
        } else {
            append_type_and_length(1u, static_cast<uint64_t>(-(i + 1)), out);
        }
        return true;
    }
    if (value.as_uint64(&u)) {
        append_type_and_length(0u, u, out);
        return true;
    }
    if (value.as_double(&d)) {
        out->push_back(static_cast<uint8_t>((7u << 5) | 27u));
        const uint64_t bits = std::bit_cast<uint64_t>(d);
        out->push_back(static_cast<uint8_t>((bits >> 56) & 0xFFu));
        out->push_back(static_cast<uint8_t>((bits >> 48) & 0xFFu));
        out->push_back(static_cast<uint8_t>((bits >> 40) & 0xFFu));
        out->push_back(static_cast<uint8_t>((bits >> 32) & 0xFFu));
        out->push_back(static_cast<uint8_t>((bits >> 24) & 0xFFu));
        out->push_back(static_cast<uint8_t>((bits >> 16) & 0xFFu));
        out->push_back(static_cast<uint8_t>((bits >> 8) & 0xFFu));
        out->push_back(static_cast<uint8_t>(bits & 0xFFu));
        return true;
    }
    if (value.as_string(&s)) {
        append_text(s, out);
        return true;
    }
    if (value.as_bytes(&bytes)) {
        append_type_and_length(2u, bytes.size(), out);
        out->insert(out->end(), bytes.begin(), bytes.end());
        return true;
    }
    return false;
}

inline bool decode_additional_u64(std::span<const uint8_t> bytes, size_t* const cursor, const uint8_t additional, uint64_t* const out) {
    if (cursor == nullptr || out == nullptr) {
        return false;
    }
    if (additional <= 23u) {
        *out = additional;
        return true;
    }
    if (additional == 24u) {
        if (*cursor >= bytes.size()) {
            return false;
        }
        *out = bytes[*cursor];
        *cursor += 1u;
        return true;
    }
    if (additional == 25u) {
        if ((bytes.size() - *cursor) < 2u) {
            return false;
        }
        *out = (static_cast<uint64_t>(bytes[*cursor]) << 8u) | static_cast<uint64_t>(bytes[*cursor + 1u]);
        *cursor += 2u;
        return true;
    }
    if (additional == 26u) {
        if ((bytes.size() - *cursor) < 4u) {
            return false;
        }
        *out = (static_cast<uint64_t>(bytes[*cursor]) << 24u) |
               (static_cast<uint64_t>(bytes[*cursor + 1u]) << 16u) |
               (static_cast<uint64_t>(bytes[*cursor + 2u]) << 8u) |
               static_cast<uint64_t>(bytes[*cursor + 3u]);
        *cursor += 4u;
        return true;
    }
    if (additional == 27u) {
        if ((bytes.size() - *cursor) < 8u) {
            return false;
        }
        *out = (static_cast<uint64_t>(bytes[*cursor]) << 56u) |
               (static_cast<uint64_t>(bytes[*cursor + 1u]) << 48u) |
               (static_cast<uint64_t>(bytes[*cursor + 2u]) << 40u) |
               (static_cast<uint64_t>(bytes[*cursor + 3u]) << 32u) |
               (static_cast<uint64_t>(bytes[*cursor + 4u]) << 24u) |
               (static_cast<uint64_t>(bytes[*cursor + 5u]) << 16u) |
               (static_cast<uint64_t>(bytes[*cursor + 6u]) << 8u) |
               static_cast<uint64_t>(bytes[*cursor + 7u]);
        *cursor += 8u;
        return true;
    }
    return false;
}

inline bool skip_cbor_item(std::span<const uint8_t> bytes, size_t* const cursor) {
    if (cursor == nullptr || *cursor >= bytes.size()) {
        return false;
    }
    const uint8_t head = bytes[*cursor];
    *cursor += 1u;
    const uint8_t major = static_cast<uint8_t>(head >> 5u);
    const uint8_t additional = static_cast<uint8_t>(head & 0x1Fu);
    uint64_t count = 0u;

    if (major == 0u || major == 1u) {
        return decode_additional_u64(bytes, cursor, additional, &count);
    }
    if (major == 2u || major == 3u) {
        if (!decode_additional_u64(bytes, cursor, additional, &count)) {
            return false;
        }
        if (count > (bytes.size() - *cursor)) {
            return false;
        }
        *cursor += static_cast<size_t>(count);
        return true;
    }
    if (major == 4u) {
        if (!decode_additional_u64(bytes, cursor, additional, &count)) {
            return false;
        }
        for (uint64_t i = 0u; i < count; ++i) {
            if (!skip_cbor_item(bytes, cursor)) {
                return false;
            }
        }
        return true;
    }
    if (major == 5u) {
        if (!decode_additional_u64(bytes, cursor, additional, &count)) {
            return false;
        }
        for (uint64_t i = 0u; i < count; ++i) {
            if (!skip_cbor_item(bytes, cursor) || !skip_cbor_item(bytes, cursor)) {
                return false;
            }
        }
        return true;
    }
    if (major == 7u) {
        if (additional <= 23u) {
            return true;
        }
        if (additional == 24u) {
            if (*cursor >= bytes.size()) {
                return false;
            }
            *cursor += 1u;
            return true;
        }
        if (additional == 25u) {
            if ((bytes.size() - *cursor) < 2u) {
                return false;
            }
            *cursor += 2u;
            return true;
        }
        if (additional == 26u) {
            if ((bytes.size() - *cursor) < 4u) {
                return false;
            }
            *cursor += 4u;
            return true;
        }
        if (additional == 27u) {
            if ((bytes.size() - *cursor) < 8u) {
                return false;
            }
            *cursor += 8u;
            return true;
        }
    }
    return false;
}

inline bool decode_data_values_map_payload(
    const std::vector<uint8_t>& payload,
    prf::cbor::StringKeyValueMap* const out_values
) {
    if (out_values == nullptr) {
        return false;
    }
    out_values->clear();
    if (prf::cbor::decode_string_map(payload, out_values)) {
        return true;
    }

    const std::span<const uint8_t> bytes(payload.data(), payload.size());
    size_t cursor = 0u;
    if (bytes.empty()) {
        return false;
    }
    const uint8_t head = bytes[cursor++];
    if ((head >> 5u) != 5u) {
        return false;
    }
    uint64_t pair_count = 0u;
    if (!decode_additional_u64(bytes, &cursor, static_cast<uint8_t>(head & 0x1Fu), &pair_count)) {
        return false;
    }

    uint64_t kind_value = 0xFFFFFFFFu;
    size_t values_start = 0u;
    size_t values_end = 0u;
    for (uint64_t i = 0u; i < pair_count; ++i) {
        if (cursor >= bytes.size()) {
            return false;
        }
        const uint8_t key_head = bytes[cursor++];
        if ((key_head >> 5u) != 0u) {
            return false;
        }
        uint64_t key = 0u;
        if (!decode_additional_u64(bytes, &cursor, static_cast<uint8_t>(key_head & 0x1Fu), &key)) {
            return false;
        }

        const size_t value_start = cursor;
        if (key == 1u) {
            if (cursor >= bytes.size()) {
                return false;
            }
            const uint8_t value_head = bytes[cursor++];
            if ((value_head >> 5u) != 0u) {
                return false;
            }
            if (!decode_additional_u64(bytes, &cursor, static_cast<uint8_t>(value_head & 0x1Fu), &kind_value)) {
                return false;
            }
            continue;
        }
        if (!skip_cbor_item(bytes, &cursor)) {
            return false;
        }
        if (key == 30u) {
            values_start = value_start;
            values_end = cursor;
        }
    }

    if (kind_value != static_cast<uint64_t>(prf::control::protocol::wire::Kind::Data) ||
        values_start >= values_end || values_end > bytes.size()) {
        return false;
    }

    std::vector<uint8_t> values_bytes(bytes.begin() + static_cast<std::ptrdiff_t>(values_start), bytes.begin() + static_cast<std::ptrdiff_t>(values_end));
    return prf::cbor::decode_string_map(values_bytes, out_values);
}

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
        prf::cbor::UnsignedKeyValueMap protected_map{};
        protected_map.emplace_back(1u, prf::cbor::Value(static_cast<int64_t>(prf::cose::kCoseAlgEdDSA)));
        protected_map.emplace_back(3u, prf::cbor::Value(static_cast<uint64_t>(content_format)));
        protected_map.emplace_back(4u, prf::cbor::Value(std::vector<uint8_t>(admin_key_id_.begin(), admin_key_id_.end())));
        if (!nonce.empty()) {
            protected_map.emplace_back(
                prf::cose::kPacketRfHeaderNonce,
                prf::cbor::Value(std::vector<uint8_t>(nonce.begin(), nonce.end()))
            );
        }

        std::vector<uint8_t> protected_headers{};
        REQUIRE(prf::cbor::encode_unsigned_map_canonical(protected_map, &protected_headers));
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
        prf::cbor::UnsignedKeyValueMap protected_map{};
        protected_map.emplace_back(1u, prf::cbor::Value(static_cast<int64_t>(prf::cose::kCoseAlgEdDSA)));
        protected_map.emplace_back(3u, prf::cbor::Value(static_cast<uint64_t>(content_format)));
        protected_map.emplace_back(4u, prf::cbor::Value(std::vector<uint8_t>(admin_key_id_.begin(), admin_key_id_.end())));
        protected_map.emplace_back(
            prf::cose::kPacketRfHeaderNonce,
            prf::cbor::Value(std::vector<uint8_t>(nonce.begin(), nonce.end()))
        );
        protected_map.emplace_back(prf::cose::kPacketRfHeaderBootstrapCode, prf::cbor::Value(static_cast<uint64_t>(bootstrap_code)));
        protected_map.emplace_back(
            prf::cose::kPacketRfHeaderBootstrapKey,
            prf::cbor::Value(std::vector<uint8_t>(admin_keys_.public_key.begin(), admin_keys_.public_key.end()))
        );

        std::vector<uint8_t> protected_headers{};
        REQUIRE(prf::cbor::encode_unsigned_map_canonical(protected_map, &protected_headers));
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

private:
    prf::crypto::Ed25519PublicKey device_public_key_{};
    prf::crypto::KeyId device_key_id_{};
    prf::crypto::DeviceKeyPair device_keys_{};
    prf::crypto::DeviceKeyPair admin_keys_{};
    prf::crypto::KeyId admin_key_id_{};
    bool admin_key_is_admin_ = false;
    std::vector<prf::crypto::TrustedKeyRecord> records_{};
};

inline bool encode_control_request_payload(
    const std::string_view command_path,
    const prf::cbor::StringKeyValueMap& args,
    std::vector<uint8_t>* const out_payload
) {
    if (out_payload == nullptr || command_path.empty()) {
        return false;
    }
    out_payload->clear();

    append_type_and_length(5u, args.empty() ? 1u : 2u, out_payload);
    append_type_and_length(0u, 0u, out_payload);  // 0=path
    append_text(command_path, out_payload);

    if (!args.empty()) {
        append_type_and_length(0u, 1u, out_payload);  // 1=args
        append_type_and_length(5u, args.size(), out_payload);
        for (const auto& [key, value] : args) {
            append_text(key, out_payload);
            if (!append_scalar_value(value, out_payload)) {
                out_payload->clear();
                return false;
            }
        }
    }

    return true;
}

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
