#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "coap/coap.hpp"

namespace {

constexpr uint8_t kCodeContent = prf::coap::make_code(2u, 5u);
constexpr uint8_t kCodeNotFound = prf::coap::make_code(4u, 4u);
constexpr uint16_t kContentFormatCbor = 60u;

struct PingContext final {
    uint32_t now_seconds = 0u;
    bool called = false;
};

bool ping_callback(const prf::coap::Request& request, prf::coap::Response* const out, void* const user_ctx) {
    if (out == nullptr || user_ctx == nullptr) {
        return false;
    }
    auto* ctx = static_cast<PingContext*>(user_ctx);
    ctx->called = true;

    out->code = kCodeContent;
    if (!out->append_payload(request.payload) ||
        !out->append_payload_byte(static_cast<uint8_t>((ctx->now_seconds >> 24) & 0xFFu)) ||
        !out->append_payload_byte(static_cast<uint8_t>((ctx->now_seconds >> 16) & 0xFFu)) ||
        !out->append_payload_byte(static_cast<uint8_t>((ctx->now_seconds >> 8) & 0xFFu)) ||
        !out->append_payload_byte(static_cast<uint8_t>(ctx->now_seconds & 0xFFu))) {
        return false;
    }
    out->has_content_format = true;
    out->content_format = kContentFormatCbor;
    return true;
}

void encode_option(const uint8_t delta, const std::span<const uint8_t> value, std::vector<uint8_t>* const out) {
    REQUIRE(out != nullptr);
    REQUIRE(delta <= 12u);
    REQUIRE(value.size() <= 12u);
    out->push_back(static_cast<uint8_t>((delta << 4) | static_cast<uint8_t>(value.size())));
    out->insert(out->end(), value.begin(), value.end());
}

std::vector<uint8_t> make_request(
    const uint8_t method_code,
    const std::string& path,
    const std::vector<uint8_t>& payload,
    const std::vector<uint8_t>& token,
    const uint16_t message_id,
    const bool has_content_format = false,
    const uint16_t content_format = 0u
) {
    std::vector<uint8_t> bytes{};
    bytes.push_back(static_cast<uint8_t>((1u << 6) | (0u << 4) | static_cast<uint8_t>(token.size())));
    bytes.push_back(method_code);
    bytes.push_back(static_cast<uint8_t>((message_id >> 8) & 0xFFu));
    bytes.push_back(static_cast<uint8_t>(message_id & 0xFFu));
    bytes.insert(bytes.end(), token.begin(), token.end());

    uint16_t prev_opt = 0u;
    if (path != "/") {
        std::string segment{};
        for (const char ch : path) {
            if (ch == '/') {
                if (!segment.empty()) {
                    const uint16_t opt = 11u;
                    encode_option(
                        static_cast<uint8_t>(opt - prev_opt),
                        std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(segment.data()), segment.size()),
                        &bytes
                    );
                    prev_opt = opt;
                    segment.clear();
                }
                continue;
            }
            segment.push_back(ch);
        }
        if (!segment.empty()) {
            const uint16_t opt = 11u;
            encode_option(
                static_cast<uint8_t>(opt - prev_opt),
                std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(segment.data()), segment.size()),
                &bytes
            );
            prev_opt = opt;
        }
    }

    if (has_content_format && !payload.empty()) {
        if (content_format <= 0xFFu) {
            const std::array<uint8_t, 1> value = {static_cast<uint8_t>(content_format)};
            encode_option(static_cast<uint8_t>(12u - prev_opt), value, &bytes);
        } else {
            const std::array<uint8_t, 2> value = {
                static_cast<uint8_t>((content_format >> 8) & 0xFFu),
                static_cast<uint8_t>(content_format & 0xFFu),
            };
            encode_option(static_cast<uint8_t>(12u - prev_opt), value, &bytes);
        }
    }

    if (!payload.empty()) {
        bytes.push_back(0xFFu);
        bytes.insert(bytes.end(), payload.begin(), payload.end());
    }

    return bytes;
}

bool handle_datagram(
    const prf::coap::Server& server,
    const std::span<const uint8_t> datagram,
    std::vector<uint8_t>* const out_response
) {
    if (out_response == nullptr) {
        return false;
    }
    std::array<uint8_t, prf::coap::kCoapMaxDatagramBytes> response_buffer{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> scratch_buffer{};
    std::array<char, prf::coap::kCoapMaxUriPathBytes> path_buffer{};
    std::span<const uint8_t> encoded{};
    if (!server.handle_datagram_into(
            datagram,
            std::span<uint8_t>(response_buffer),
            std::span<uint8_t>(scratch_buffer),
            std::span<char>(path_buffer),
            &encoded
        )) {
        return false;
    }
    out_response->assign(encoded.begin(), encoded.end());
    return true;
}

struct ParsedResponse final {
    uint8_t code = 0u;
    bool has_content_format = false;
    uint16_t content_format = 0u;
    std::vector<uint8_t> payload{};
};

ParsedResponse parse_response(const std::vector<uint8_t>& response) {
    REQUIRE(response.size() >= 4u);
    ParsedResponse out{};
    out.code = response[1];

    size_t cursor = 4u + (response[0] & 0x0Fu);
    uint16_t current_option = 0u;
    while (cursor < response.size()) {
        if (response[cursor] == 0xFFu) {
            ++cursor;
            break;
        }
        const uint8_t delta = static_cast<uint8_t>(response[cursor] >> 4);
        const uint8_t length = static_cast<uint8_t>(response[cursor] & 0x0Fu);
        REQUIRE(delta < 13u);
        REQUIRE(length < 13u);
        ++cursor;
        current_option = static_cast<uint16_t>(current_option + delta);
        REQUIRE(cursor + length <= response.size());
        if (current_option == 12u) {
            out.has_content_format = true;
            uint16_t value = 0u;
            for (size_t i = 0; i < length; ++i) {
                value = static_cast<uint16_t>((value << 8) | response[cursor + i]);
            }
            out.content_format = value;
        }
        cursor += length;
    }

    if (cursor <= response.size()) {
        out.payload.assign(response.begin() + static_cast<std::ptrdiff_t>(cursor), response.end());
    }
    return out;
}

}  // namespace

TEST_CASE("coap.server_routes_request_and_returns_payload") {
    PingContext ping_ctx{};
    ping_ctx.now_seconds = 123456u;

    const std::array<prf::coap::EndpointDescriptor, 1> routes = {{
        {prf::coap::Method::Get, "/ping", &ping_callback, &ping_ctx},
    }};

    prf::coap::Server server(routes);

    const std::vector<uint8_t> token = {0x11u, 0x22u};
    const std::vector<uint8_t> payload = {0xAAu, 0xBBu, 0xCCu};
    const uint16_t message_id = 0x4455u;

    const std::vector<uint8_t> request = make_request(1u, "/ping", payload, token, message_id);

    std::vector<uint8_t> response{};
    REQUIRE(handle_datagram(server, request, &response));

    const ParsedResponse parsed = parse_response(response);
    CHECK(parsed.code == kCodeContent);
    CHECK(parsed.has_content_format);
    CHECK(parsed.content_format == kContentFormatCbor);
    REQUIRE(parsed.payload.size() == payload.size() + 4u);
    CHECK(parsed.payload[0] == 0xAAu);
    CHECK(parsed.payload[1] == 0xBBu);
    CHECK(parsed.payload[2] == 0xCCu);
    CHECK(ping_ctx.called);
}

TEST_CASE("coap.server_echoes_request_token_even_with_in_place_io_buffer") {
    PingContext ping_ctx{};
    ping_ctx.now_seconds = 123456u;

    const std::array<prf::coap::EndpointDescriptor, 1> routes = {{
        {prf::coap::Method::Get, "/ping", &ping_callback, &ping_ctx},
    }};

    prf::coap::Server server(routes);

    const std::vector<uint8_t> token = {0x32u, 0x00u};
    const std::vector<uint8_t> payload = {0xAAu, 0xBBu};
    const uint16_t message_id = 0x4455u;
    const std::vector<uint8_t> request = make_request(1u, "/ping", payload, token, message_id);

    std::array<uint8_t, prf::coap::kCoapMaxDatagramBytes> io_buffer{};
    std::copy(request.begin(), request.end(), io_buffer.begin());
    std::array<uint8_t, prf::control::kControlMaxWireBytes> scratch_buffer{};
    std::array<char, prf::coap::kCoapMaxUriPathBytes> path_buffer{};
    std::span<const uint8_t> encoded{};
    REQUIRE(server.handle_datagram_into(
        std::span<const uint8_t>(io_buffer.data(), request.size()),
        std::span<uint8_t>(io_buffer),
        std::span<uint8_t>(scratch_buffer),
        std::span<char>(path_buffer),
        &encoded
    ));
    REQUIRE(encoded.size() >= 6u);
    CHECK((encoded[0] & 0x0Fu) == token.size());
    CHECK(encoded[4] == token[0]);
    CHECK(encoded[5] == token[1]);
}

TEST_CASE("coap.server_rejects_request_with_invalid_token_length") {
    PingContext ping_ctx{};

    const std::array<prf::coap::EndpointDescriptor, 1> routes = {{
        {prf::coap::Method::Get, "/ping", &ping_callback, &ping_ctx},
    }};

    prf::coap::Server server(routes);

    std::vector<uint8_t> request = {static_cast<uint8_t>((1u << 6) | 9u), 1u, 0x12u, 0x34u};

    std::vector<uint8_t> response{};
    CHECK_FALSE(handle_datagram(server, request, &response));
    CHECK_FALSE(ping_ctx.called);
}

TEST_CASE("coap.server_rejects_request_with_invalid_content_format_option_length") {
    PingContext ping_ctx{};

    const std::array<prf::coap::EndpointDescriptor, 1> routes = {{
        {prf::coap::Method::Post, "/ping", &ping_callback, &ping_ctx},
    }};

    prf::coap::Server server(routes);

    std::vector<uint8_t> request = {0x40u, 0x02u, 0x12u, 0x34u};
    request.push_back(0xB3u);
    request.push_back('p');
    request.push_back('i');
    request.push_back('n');
    request.push_back(0x33u);
    request.push_back(0x00u);
    request.push_back(0x00u);
    request.push_back(0x3Cu);
    request.push_back(0xFFu);
    request.push_back(0xAAu);

    std::vector<uint8_t> response{};
    REQUIRE(handle_datagram(server, request, &response));
    CHECK((parse_response(response).code >> 5) == 4u);
    CHECK_FALSE(ping_ctx.called);
}

TEST_CASE("coap.server_returns_not_found_for_unknown_path") {
    const std::array<prf::coap::EndpointDescriptor, 0> routes{};
    prf::coap::Server server(routes);

    const std::vector<uint8_t> request = make_request(1u, "/missing", {}, {}, 0x1002u);

    std::vector<uint8_t> response{};
    REQUIRE(handle_datagram(server, request, &response));
    CHECK(parse_response(response).code == kCodeNotFound);
}

TEST_CASE("coap.server_routes_across_multiple_endpoint_tables") {
    PingContext ping_ctx{};
    ping_ctx.now_seconds = 42u;

    const std::array<prf::coap::EndpointDescriptor, 1> first_table = {{
        {prf::coap::Method::Get, "/first", &ping_callback, &ping_ctx},
    }};
    const std::array<prf::coap::EndpointDescriptor, 1> second_table = {{
        {prf::coap::Method::Get, "/second", &ping_callback, &ping_ctx},
    }};
    const std::array<prf::coap::EndpointTableView, 2> tables = {{
        prf::coap::EndpointTableView{std::span<const prf::coap::EndpointDescriptor>(first_table.data(), first_table.size())},
        prf::coap::EndpointTableView{std::span<const prf::coap::EndpointDescriptor>(second_table.data(), second_table.size())},
    }};

    prf::coap::Server server(std::span<const prf::coap::EndpointTableView>(tables.data(), tables.size()));

    const std::vector<uint8_t> request = make_request(1u, "/second", {0x10u}, {}, 0x2001u);

    std::vector<uint8_t> response{};
    REQUIRE(handle_datagram(server, request, &response));
    CHECK(parse_response(response).code == kCodeContent);
    CHECK(ping_ctx.called);
}
