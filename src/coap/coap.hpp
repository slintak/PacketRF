#pragma once

#include <cstddef>
#include <cstring>
#include <cstdint>
#include <span>
#include <string_view>

#include "control/limits.hpp"

namespace prf::coap {

inline constexpr size_t kCoapMaxTokenBytes = 8u;
inline constexpr size_t kCoapMaxUriPathBytes = 64u;
inline constexpr size_t kCoapMaxPayloadBytes = prf::control::kControlMaxWireBytes;
inline constexpr size_t kCoapMaxContentFormatOptionBytes = 4u;
inline constexpr size_t kCoapMaxPayloadMarkerBytes = 1u;
inline constexpr size_t kCoapFixedHeaderBytes = 4u;
inline constexpr size_t kCoapMaxDatagramBytes = kCoapFixedHeaderBytes + kCoapMaxTokenBytes + kCoapMaxUriPathBytes +
    kCoapMaxContentFormatOptionBytes + kCoapMaxPayloadMarkerBytes + kCoapMaxPayloadBytes;

static_assert(
    kCoapMaxDatagramBytes >=
        kCoapFixedHeaderBytes + kCoapMaxTokenBytes + kCoapMaxContentFormatOptionBytes + kCoapMaxPayloadMarkerBytes +
            kCoapMaxPayloadBytes,
    "CoAP datagram budget must fit max control payload plus transport overhead"
);

/// CoAP request method code subset used by firmware server dispatch.
enum class Method : uint8_t {
    Get = 1,
    Post = 2,
    Put = 3,
    Delete = 4,
};

/// CoAP message type from fixed header.
enum class MessageType : uint8_t {
    Confirmable = 0,
    NonConfirmable = 1,
    Acknowledgement = 2,
    Reset = 3,
};

/// Parsed request view forwarded to endpoint callback.
struct Request final {
    Method method = Method::Get;
    MessageType message_type = MessageType::Confirmable;
    uint16_t message_id = 0u;
    std::span<const uint8_t> token{};
    std::string_view path{};
    std::span<const uint8_t> payload{};
    bool has_content_format = false;
    uint16_t content_format = 0u;
    bool signature_verified = false;
    std::span<const uint8_t> signer_key_id{};
    /// Caller-owned scratch/work buffer for endpoint processing.
    std::span<uint8_t> scratch{};
};

/// Endpoint response data returned by callback.
struct Response final {
    uint8_t code = 69u;  // 2.05 Content
    std::span<const uint8_t> payload{};
    bool has_content_format = false;
    uint16_t content_format = 60u;  // application/cbor

    void set_buffer(const std::span<uint8_t> buffer) {
        buffer_ = buffer;
        payload = {};
        used_ = 0u;
    }

    bool clear_payload() {
        payload = {};
        used_ = 0u;
        return true;
    }

    bool set_payload(const std::span<const uint8_t> bytes) {
        payload = bytes;
        used_ = 0u;
        return true;
    }

    bool append_payload(const std::span<const uint8_t> bytes) {
        if (bytes.empty()) {
            return true;
        }
        if (used_ == 0u) {
            if (buffer_.empty()) {
                return false;
            }
            payload = {};
        }
        if (used_ + bytes.size() > buffer_.size()) {
            return false;
        }
        std::memcpy(buffer_.data() + used_, bytes.data(), bytes.size());
        used_ += bytes.size();
        payload = std::span<const uint8_t>(buffer_.data(), used_);
        return true;
    }

    bool append_payload_byte(const uint8_t byte) {
        return append_payload(std::span<const uint8_t>(&byte, 1u));
    }

    std::span<uint8_t> writable_payload_buffer() const { return buffer_; }

private:
    std::span<uint8_t> buffer_{};
    size_t used_ = 0u;
};

/// Endpoint callback type.
using EndpointCallback = bool (*)(const Request& request, Response* out_response, void* user_ctx);

/// Static endpoint descriptor consumed by CoAP server.
struct EndpointDescriptor final {
    Method method = Method::Get;
    const char* path = "/";
    EndpointCallback callback = nullptr;
    void* user_ctx = nullptr;
};

/// Immutable view of one static endpoint table.
struct EndpointTableView final {
    std::span<const EndpointDescriptor> endpoints{};
};

/// Minimal CoAP server and router.
///
/// The server parses one datagram, resolves endpoint from static descriptor
/// table, invokes callback, and encodes CoAP reply.
/// Transport I/O is handled outside this class.
class Server final {
public:
    /// Constructs server with static endpoint table.
    explicit Server(std::span<const EndpointDescriptor> endpoints)
        : single_endpoint_table_{endpoints},
          endpoint_tables_(&single_endpoint_table_, 1u) {}

    /// Constructs server with multiple static endpoint tables.
    ///
    /// The server does not copy endpoint descriptors. All referenced tables
    /// must stay valid for the whole server lifetime.
    explicit Server(std::span<const EndpointTableView> endpoint_tables) : endpoint_tables_(endpoint_tables) {}

    /// Handles one request datagram and writes one response datagram into caller buffers.
    bool handle_datagram_into(
        std::span<const uint8_t> datagram,
        std::span<uint8_t> response_buffer,
        std::span<uint8_t> scratch_buffer,
        std::span<char> path_buffer,
        std::span<const uint8_t>* out_response
    ) const;

private:
    EndpointTableView single_endpoint_table_{};
    std::span<const EndpointTableView> endpoint_tables_{};
};

/// Helper for building CoAP code byte from class and detail fields.
constexpr uint8_t make_code(const uint8_t cls, const uint8_t detail) {
    return static_cast<uint8_t>((cls << 5) | (detail & 0x1Fu));
}

}  // namespace prf::coap
