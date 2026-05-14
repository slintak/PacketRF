#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "control_test_support.hpp"
#include "cose/cose.hpp"

namespace {

TEST_CASE("control.cose.decode_roundtrip_preserves_standard_headers") {
    prf::control::test::FakeKeyService key_service{};
    key_service.add_admin_key();

    const std::array<uint8_t, prf::cose::kPacketRfNonceSize> nonce = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    const std::vector<uint8_t> payload = {0x01u, 0x02u, 0x03u, 0x04u};
    const std::vector<uint8_t> message = key_service.sign_admin_cose(payload, 60u, nonce);

    prf::cose::CoseSign1View view{};
    REQUIRE(prf::cose::cose_sign1_decode_view(message, &view));

    CHECK(view.has_content_format);
    CHECK(view.content_format == 60u);
    CHECK(view.key_id.size() == key_service.admin_key_id().size());
    CHECK(std::equal(view.key_id.begin(), view.key_id.end(), key_service.admin_key_id().begin()));
    CHECK(view.nonce.size() == nonce.size());
    CHECK(std::equal(view.nonce.begin(), view.nonce.end(), nonce.begin()));
    CHECK(view.payload.size() == payload.size());
    CHECK(std::equal(view.payload.begin(), view.payload.end(), payload.begin()));
    CHECK(!view.has_bootstrap_code);
    CHECK(view.bootstrap_key.empty());
}

TEST_CASE("control.cose.decode_roundtrip_preserves_bootstrap_headers") {
    prf::control::test::FakeKeyService key_service{};
    key_service.add_admin_key();

    const std::array<uint8_t, prf::cose::kPacketRfNonceSize> nonce = {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};
    const std::vector<uint8_t> payload = {0xA1u, 0x01u};
    constexpr uint8_t kBootstrapCode = 0b1010u;
    const std::vector<uint8_t> message = key_service.sign_admin_cose_bootstrap(payload, 60u, nonce, kBootstrapCode);

    prf::cose::CoseSign1View view{};
    REQUIRE(prf::cose::cose_sign1_decode_view(message, &view));

    CHECK(view.has_content_format);
    CHECK(view.content_format == 60u);
    CHECK(view.has_bootstrap_code);
    CHECK(view.bootstrap_code == kBootstrapCode);
    CHECK(view.nonce.size() == nonce.size());
    CHECK(std::equal(view.nonce.begin(), view.nonce.end(), nonce.begin()));
    CHECK(view.bootstrap_key.size() == key_service.admin_public_key().size());
    CHECK(std::equal(view.bootstrap_key.begin(), view.bootstrap_key.end(), key_service.admin_public_key().begin()));
}

}  // namespace
