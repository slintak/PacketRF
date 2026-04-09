#include <array>
#include <cstdint>
#include <random>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "control/limits.hpp"
#include "control/protocol/message_decoder.hpp"
#include "cose/cose.hpp"

namespace {

std::vector<uint8_t> random_bytes(std::mt19937& rng, const size_t size) {
    std::vector<uint8_t> bytes(size);
    std::uniform_int_distribution<int> dist(0, 255);
    for (size_t i = 0; i < size; ++i) {
        bytes[i] = static_cast<uint8_t>(dist(rng));
    }
    return bytes;
}

bool span_inside(const std::span<const uint8_t> container, const std::span<const uint8_t> view) {
    if (view.empty()) {
        return true;
    }
    const uintptr_t begin = reinterpret_cast<uintptr_t>(container.data());
    const uintptr_t end = begin + container.size();
    const uintptr_t view_begin = reinterpret_cast<uintptr_t>(view.data());
    const uintptr_t view_end = view_begin + view.size();
    return view_begin >= begin && view_end <= end;
}

}  // namespace

TEST_CASE("control.fuzz_like.request_decoder_handles_random_payloads_without_contract_violation") {
    std::mt19937 rng(0xC0DEC0DEu);
    std::uniform_int_distribution<size_t> size_dist(1u, prf::control::kControlMaxWireBytes);

    for (size_t i = 0; i < 2000u; ++i) {
        const std::vector<uint8_t> payload = random_bytes(rng, size_dist(rng));
        std::array<prf::control::RequestArgView, prf::control::kControlMaxRequestFields> args{};
        std::string_view path{};
        size_t arg_count = 0u;
        const bool ok = prf::control::protocol::decode_request_payload(payload, args, &path, &arg_count);
        if (!ok) {
            continue;
        }
        CHECK(!path.empty());
        CHECK(path.size() <= prf::control::kControlMaxPathBytes);
        CHECK(arg_count <= prf::control::kControlMaxRequestFields);
        CHECK(arg_count <= args.size());
        for (size_t j = 0; j < arg_count; ++j) {
            CHECK(args[j].key.size() <= prf::control::kControlMaxKeyBytes);
        }
    }
}

TEST_CASE("control.fuzz_like.cose_decode_view_handles_random_payloads_without_invalid_views") {
    std::mt19937 rng(0xBADC0DEu);
    std::uniform_int_distribution<size_t> size_dist(1u, prf::control::kControlMaxWireBytes);

    for (size_t i = 0; i < 2000u; ++i) {
        const std::vector<uint8_t> payload = random_bytes(rng, size_dist(rng));
        prf::cose::CoseSign1View view{};
        const bool ok = prf::cose::cose_sign1_decode_view(payload, &view);
        if (!ok) {
            continue;
        }
        const std::span<const uint8_t> payload_span(payload.data(), payload.size());
        CHECK(span_inside(payload_span, view.protected_headers));
        CHECK(span_inside(payload_span, view.payload));
        CHECK(span_inside(payload_span, view.signature));
        CHECK(span_inside(payload_span, view.key_id));
        CHECK(span_inside(payload_span, view.nonce));
        CHECK(span_inside(payload_span, view.bootstrap_key));
    }
}
