#include "coap/coap.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <cstdint>
#include <limits>
#include <string_view>

namespace prf::coap {

namespace {

constexpr uint8_t kVersion1 = 1u;
constexpr uint16_t kOptionUriPath = 11u;
constexpr uint16_t kOptionContentFormat = 12u;

constexpr uint8_t kCodeBadRequest = make_code(4u, 0u);
constexpr uint8_t kCodeNotFound = make_code(4u, 4u);
constexpr uint8_t kCodeMethodNotAllowed = make_code(4u, 5u);
constexpr uint8_t kCodeInternalServerError = make_code(5u, 0u);

struct ParsedRequestMeta final {
    MessageType message_type = MessageType::Confirmable;
    uint16_t message_id = 0u;
    uint8_t code = 0u;
    std::span<const uint8_t> token{};
    std::string_view path{};
    std::span<const uint8_t> payload{};
    bool has_content_format = false;
    uint16_t content_format = 0u;
};

bool decode_extended_value(
    std::span<const uint8_t> in,
    size_t* const cursor,
    const uint8_t nibble,
    uint16_t* const out_value
) {
    if (cursor == nullptr || out_value == nullptr) {
        return false;
    }

    if (nibble <= 12u) {
        *out_value = nibble;
        return true;
    }
    if (nibble == 13u) {
        if (*cursor >= in.size()) {
            return false;
        }
        *out_value = static_cast<uint16_t>(13u + in[*cursor]);
        *cursor += 1u;
        return true;
    }
    if (nibble == 14u) {
        if (*cursor + 1u >= in.size()) {
            return false;
        }
        const uint16_t hi = static_cast<uint16_t>(in[*cursor]);
        const uint16_t lo = static_cast<uint16_t>(in[*cursor + 1u]);
        *out_value = static_cast<uint16_t>(269u + ((hi << 8) | lo));
        *cursor += 2u;
        return true;
    }
    return false;
}

bool append_uri_path_segment(
    const std::span<char> path_buffer,
    size_t* const io_used,
    const std::span<const uint8_t> segment,
    bool* const io_has_uri_path
) {
    if (io_used == nullptr || io_has_uri_path == nullptr || (*io_used == 0u) || path_buffer.empty()) {
        return false;
    }
    if (!*io_has_uri_path) {
        *io_has_uri_path = true;
    } else if (*io_used >= path_buffer.size()) {
        return false;
    } else {
        path_buffer[*io_used] = '/';
        *io_used += 1u;
    }
    if (*io_used + segment.size() > path_buffer.size()) {
        return false;
    }
    if (!segment.empty()) {
        std::memcpy(path_buffer.data() + *io_used, segment.data(), segment.size());
        *io_used += segment.size();
    }
    return true;
}

bool parse_request(
    const std::span<const uint8_t> datagram,
    const std::span<char> path_buffer,
    ParsedRequestMeta* const out_meta
) {
    if (out_meta == nullptr || datagram.size() < 4u || path_buffer.empty()) {
        return false;
    }

    const uint8_t first = datagram[0];
    const uint8_t version = static_cast<uint8_t>(first >> 6);
    if (version != kVersion1) {
        return false;
    }
    const uint8_t type_bits = static_cast<uint8_t>((first >> 4) & 0x03u);
    const uint8_t token_len = static_cast<uint8_t>(first & 0x0Fu);
    if (token_len > 8u) {
        return false;
    }

    if (4u + token_len > datagram.size()) {
        return false;
    }

    out_meta->message_type = static_cast<MessageType>(type_bits);
    out_meta->code = datagram[1];
    out_meta->message_id = static_cast<uint16_t>((static_cast<uint16_t>(datagram[2]) << 8) | datagram[3]);
    out_meta->token = datagram.subspan(4u, token_len);

    size_t cursor = 4u + token_len;
    uint16_t current_option_number = 0u;
    path_buffer[0] = '/';
    size_t path_used = 1u;
    bool has_uri_path = false;

    while (cursor < datagram.size()) {
        const uint8_t marker = datagram[cursor];
        if (marker == 0xFFu) {
            cursor += 1u;
            if (cursor > datagram.size()) {
                return false;
            }
            break;
        }

        const uint8_t delta_nibble = static_cast<uint8_t>(marker >> 4);
        const uint8_t len_nibble = static_cast<uint8_t>(marker & 0x0Fu);
        cursor += 1u;

        uint16_t option_delta = 0u;
        uint16_t option_length = 0u;
        if (!decode_extended_value(datagram, &cursor, delta_nibble, &option_delta)) {
            return false;
        }
        if (!decode_extended_value(datagram, &cursor, len_nibble, &option_length)) {
            return false;
        }
        if (cursor + option_length > datagram.size()) {
            return false;
        }

        current_option_number = static_cast<uint16_t>(current_option_number + option_delta);

        const std::span<const uint8_t> option_value = datagram.subspan(cursor, option_length);
        cursor += option_length;

        if (current_option_number == kOptionUriPath) {
            if (!append_uri_path_segment(path_buffer, &path_used, option_value, &has_uri_path)) {
                return false;
            }
        } else if (current_option_number == kOptionContentFormat) {
            if (option_value.empty() || option_value.size() > 2u) {
                return false;
            }
            uint16_t value = 0u;
            for (const uint8_t byte : option_value) {
                value = static_cast<uint16_t>((value << 8) | byte);
            }
            out_meta->has_content_format = true;
            out_meta->content_format = value;
        }
    }

    out_meta->path = std::string_view(path_buffer.data(), has_uri_path ? path_used : 1u);
    out_meta->payload = datagram.subspan(cursor);
    return true;
}

Method decode_method(const uint8_t code) {
    switch (code) {
        case 1u:
            return Method::Get;
        case 2u:
            return Method::Post;
        case 3u:
            return Method::Put;
        case 4u:
            return Method::Delete;
        default:
            return static_cast<Method>(0u);
    }
}

bool is_valid_method(const Method method) {
    return method == Method::Get || method == Method::Post || method == Method::Put || method == Method::Delete;
}

bool append_option_u16(
    const uint16_t option_number,
    const uint16_t value,
    uint16_t* const io_previous,
    const std::span<uint8_t> out,
    size_t* const io_used
) {
    if (io_previous == nullptr || io_used == nullptr) {
        return false;
    }

    const uint16_t delta = static_cast<uint16_t>(option_number - *io_previous);

    const uint16_t option_len = (value <= 0xFFu) ? 1u : 2u;

    uint8_t delta_nibble = 0u;
    std::array<uint8_t, 2> delta_ext{};
    size_t delta_ext_size = 0u;
    uint8_t len_nibble = 0u;
    std::array<uint8_t, 2> len_ext{};
    size_t len_ext_size = 0u;

    if (delta <= 12u) {
        delta_nibble = static_cast<uint8_t>(delta);
    } else if (delta <= 268u) {
        delta_nibble = 13u;
        delta_ext[delta_ext_size++] = static_cast<uint8_t>(delta - 13u);
    } else {
        delta_nibble = 14u;
        const uint16_t x = static_cast<uint16_t>(delta - 269u);
        delta_ext[delta_ext_size++] = static_cast<uint8_t>((x >> 8) & 0xFFu);
        delta_ext[delta_ext_size++] = static_cast<uint8_t>(x & 0xFFu);
    }

    if (option_len <= 12u) {
        len_nibble = static_cast<uint8_t>(option_len);
    } else if (option_len <= 268u) {
        len_nibble = 13u;
        len_ext[len_ext_size++] = static_cast<uint8_t>(option_len - 13u);
    } else {
        len_nibble = 14u;
        const uint16_t x = static_cast<uint16_t>(option_len - 269u);
        len_ext[len_ext_size++] = static_cast<uint8_t>((x >> 8) & 0xFFu);
        len_ext[len_ext_size++] = static_cast<uint8_t>(x & 0xFFu);
    }

    const size_t total_size = 1u + delta_ext_size + len_ext_size + option_len;
    if (*io_used + total_size > out.size()) {
        return false;
    }
    out[*io_used] = static_cast<uint8_t>((delta_nibble << 4) | len_nibble);
    *io_used += 1u;
    for (size_t i = 0; i < delta_ext_size; ++i) {
        out[*io_used] = delta_ext[i];
        *io_used += 1u;
    }
    for (size_t i = 0; i < len_ext_size; ++i) {
        out[*io_used] = len_ext[i];
        *io_used += 1u;
    }
    if (option_len == 1u) {
        out[*io_used] = static_cast<uint8_t>(value & 0xFFu);
        *io_used += 1u;
    } else {
        out[*io_used] = static_cast<uint8_t>((value >> 8) & 0xFFu);
        *io_used += 1u;
        out[*io_used] = static_cast<uint8_t>(value & 0xFFu);
        *io_used += 1u;
    }

    *io_previous = option_number;
    return true;
}

bool encode_response_into(
    const ParsedRequestMeta& request,
    const Response& response,
    std::span<const uint8_t> payload,
    const bool has_content_format,
    const uint16_t content_format,
    const std::span<uint8_t> out_response,
    std::span<const uint8_t>* const out_bytes
) {
    if (out_bytes == nullptr || request.token.size() > kCoapMaxTokenBytes || out_response.size() < 4u + request.token.size()) {
        return false;
    }
    std::array<uint8_t, kCoapMaxTokenBytes> token_copy{};
    if (!request.token.empty()) {
        std::memcpy(token_copy.data(), request.token.data(), request.token.size());
    }
    std::array<uint8_t, kCoapFixedHeaderBytes + kCoapMaxTokenBytes + kCoapMaxContentFormatOptionBytes + kCoapMaxPayloadMarkerBytes>
        prefix{};
    size_t prefix_used = 0u;

    const MessageType response_type =
        (request.message_type == MessageType::Confirmable) ? MessageType::Acknowledgement : MessageType::NonConfirmable;

    const uint8_t header0 = static_cast<uint8_t>(
        (kVersion1 << 6) | ((static_cast<uint8_t>(response_type) & 0x03u) << 4) |
        static_cast<uint8_t>(request.token.size())
    );
    prefix[prefix_used++] = header0;
    prefix[prefix_used++] = response.code;
    prefix[prefix_used++] = static_cast<uint8_t>((request.message_id >> 8) & 0xFFu);
    prefix[prefix_used++] = static_cast<uint8_t>(request.message_id & 0xFFu);
    std::memcpy(prefix.data() + prefix_used, token_copy.data(), request.token.size());
    prefix_used += request.token.size();

    uint16_t previous_option = 0u;
    if (has_content_format &&
        !append_option_u16(kOptionContentFormat, content_format, &previous_option, std::span<uint8_t>(prefix), &prefix_used)) {
        return false;
    }

    const size_t payload_offset = prefix_used + (payload.empty() ? 0u : 1u);
    const size_t total_size = payload_offset + payload.size();
    if (total_size > out_response.size()) {
        return false;
    }

    if (!payload.empty()) {
        const auto* const payload_begin = payload.data();
        const auto* const response_begin = out_response.data();
        const auto* const response_end = response_begin + out_response.size();
        if (payload_begin >= response_begin && payload_begin < response_end) {
            std::memmove(out_response.data() + payload_offset, payload_begin, payload.size());
        } else {
            std::memcpy(out_response.data() + payload_offset, payload.data(), payload.size());
        }
        prefix[prefix_used++] = 0xFFu;
    }

    std::memcpy(out_response.data(), prefix.data(), prefix_used);
    *out_bytes = out_response.first(total_size);
    return true;
}

}  // namespace

bool Server::handle_datagram_into(
    const std::span<const uint8_t> datagram,
    const std::span<uint8_t> response_buffer,
    const std::span<uint8_t> scratch_buffer,
    const std::span<char> path_buffer,
    std::span<const uint8_t>* const out_response
) const {
    if (out_response == nullptr) {
        return false;
    }
    *out_response = {};

    ParsedRequestMeta parsed{};
    if (!parse_request(datagram, path_buffer, &parsed)) {
        return false;
    }
    std::array<uint8_t, kCoapMaxTokenBytes> stable_token{};
    if (!parsed.token.empty()) {
        std::memcpy(stable_token.data(), parsed.token.data(), parsed.token.size());
    }
    ParsedRequestMeta response_request = parsed;
    response_request.token = std::span<const uint8_t>(stable_token.data(), parsed.token.size());

    const Method method = decode_method(parsed.code);
    if (!is_valid_method(method)) {
        Response response{};
        response.code = kCodeBadRequest;
        return encode_response_into(response_request, response, {}, false, 0u, response_buffer, out_response);
    }

    const EndpointDescriptor* route = nullptr;
    bool path_found = false;
    for (const auto& table : endpoint_tables_) {
        for (const auto& endpoint : table.endpoints) {
            if (endpoint.path == nullptr) {
                continue;
            }
            if (parsed.path != endpoint.path) {
                continue;
            }
            path_found = true;
            if (method == endpoint.method) {
                route = &endpoint;
                break;
            }
        }
        if (route != nullptr) {
            break;
        }
    }

    Response response{};
    if (route == nullptr) {
        response.code = path_found ? kCodeMethodNotAllowed : kCodeNotFound;
        return encode_response_into(response_request, response, {}, false, 0u, response_buffer, out_response);
    }

    Request request{};
    request.method = method;
    request.message_type = parsed.message_type;
    request.message_id = parsed.message_id;
    request.token = response_request.token;
    request.path = parsed.path;
    request.scratch = scratch_buffer;
    response.set_buffer(response_buffer);
    request.payload = parsed.payload;
    request.has_content_format = parsed.has_content_format;
    request.content_format = parsed.content_format;

    if (route->callback == nullptr) {
        response.code = kCodeInternalServerError;
        return encode_response_into(response_request, response, {}, false, 0u, response_buffer, out_response);
    }

    if (!route->callback(request, &response, route->user_ctx)) {
        response.code = kCodeInternalServerError;
        response.clear_payload();
    }

    std::span<const uint8_t> response_payload = response.payload;

    return encode_response_into(
        response_request,
        response,
        response_payload,
        response.has_content_format,
        response.content_format,
        response_buffer,
        out_response
    );
}

}  // namespace prf::coap
