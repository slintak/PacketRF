#include <array>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "crypto/ed25519.hpp"

namespace {

uint8_t hex_nibble(const char c) {
    if (c >= '0' && c <= '9') {
        return static_cast<uint8_t>(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return static_cast<uint8_t>(10 + (c - 'a'));
    }
    if (c >= 'A' && c <= 'F') {
        return static_cast<uint8_t>(10 + (c - 'A'));
    }
    return 0u;
}

template <size_t N>
std::array<uint8_t, N> hex_to_array(const char* hex) {
    std::array<uint8_t, N> out{};
    for (size_t i = 0; i < N; ++i) {
        const uint8_t hi = hex_nibble(hex[i * 2u]);
        const uint8_t lo = hex_nibble(hex[i * 2u + 1u]);
        out[i] = static_cast<uint8_t>((hi << 4u) | lo);
    }
    return out;
}

}  // namespace

TEST_CASE("ed25519 key pair and signatures match RFC8032 vector 1", "[crypto][ed25519]") {
    const auto seed = hex_to_array<32>(
        "9d61b19deffd5a60ba844af492ec2cc4"
        "4449c5697b326919703bac031cae7f60"
    );
    const auto expected_public = hex_to_array<32>(
        "d75a980182b10ab7d54bfed3c964073a"
        "0ee172f3daa62325af021a68f707511a"
    );
    const auto expected_signature = hex_to_array<64>(
        "e5564300c360ac729086e2cc806e828a"
        "84877f1eb8e5d974d873e06522490155"
        "5fb8821590a33bacc61e39701cf9b46b"
        "d25bf5f0595bbe24655141438e7a100b"
    );

    prf::crypto::DeviceKeyPair key_pair{};
    REQUIRE(prf::crypto::Ed25519::key_pair_from_seed(seed, &key_pair));
    REQUIRE(key_pair.public_key == expected_public);

    prf::crypto::Ed25519Signature signature{};
    REQUIRE(prf::crypto::Ed25519::sign(key_pair.secret_key, nullptr, 0u, &signature));
    REQUIRE(signature == expected_signature);

    REQUIRE(prf::crypto::Ed25519::verify(key_pair.public_key, nullptr, 0u, signature));
}

TEST_CASE("ed25519 key id is deterministic and input-sensitive", "[crypto][ed25519]") {
    prf::crypto::Ed25519PublicKey public_a{};
    prf::crypto::Ed25519PublicKey public_b{};
    for (size_t i = 0; i < public_a.size(); ++i) {
        public_a[i] = static_cast<uint8_t>(i);
        public_b[i] = static_cast<uint8_t>(i);
    }
    public_b[0] ^= 0x55u;

    prf::crypto::KeyId id_a1{};
    prf::crypto::KeyId id_a2{};
    prf::crypto::KeyId id_b{};

    REQUIRE(prf::crypto::Ed25519::key_id(public_a, &id_a1));
    REQUIRE(prf::crypto::Ed25519::key_id(public_a, &id_a2));
    REQUIRE(prf::crypto::Ed25519::key_id(public_b, &id_b));

    REQUIRE(id_a1 == id_a2);
    REQUIRE(id_a1 != id_b);
}
