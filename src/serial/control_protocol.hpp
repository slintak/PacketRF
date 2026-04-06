#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <array>

#include "control/limits.hpp"

namespace prf::serial {

/// Wire protocol version for PacketRF serial control transport.
constexpr uint8_t kControlProtocolVersion = 1u;
/// Sentinel content-format value meaning that outer transport format is absent.
constexpr uint16_t kContentFormatAbsent = 0xFFFFu;
/// Worst-case decoded frame bytes including metadata and CRC.
constexpr size_t kDefaultMaxRawControlFrameBytes = 9u + prf::control::kControlMaxWireBytes + 4u;
/// Worst-case encoded frame bytes including framing escapes and delimiters.
constexpr size_t kDefaultMaxEncodedControlFrameBytes =
    kDefaultMaxRawControlFrameBytes + (kDefaultMaxRawControlFrameBytes / 254u) + 2u + 1u;

/// Serial control frame kind.
enum class ControlFrameKind : uint8_t {
    Request = 1u,
    Response = 2u,
};

/// Transport-layer serial framing status.
enum class ControlTransportStatus : uint8_t {
    Ok = 0u,
    InvalidFrame = 1u,
    BadCrc = 2u,
    BadLength = 3u,
    UnsupportedVersion = 4u,
    UnsupportedKind = 5u,
    InternalError = 6u,
};

/// Logical response status mapped from `ExchangeService`.
enum class ControlResponseCode : uint8_t {
    Ok = 0u,
    Changed = 1u,
    InvalidRequest = 2u,
    Unauthorized = 3u,
    NotFound = 4u,
    ServiceUnavailable = 5u,
    Busy = 6u,
};

/// Borrowed decoded view of one serial control frame.
struct ControlFrameView final {
    ControlFrameKind kind = ControlFrameKind::Request;
    uint8_t sequence = 0u;
    ControlTransportStatus transport_status = ControlTransportStatus::Ok;
    ControlResponseCode response_code = ControlResponseCode::Ok;
    bool has_content_format = false;
    uint16_t content_format = 0u;
    std::span<const uint8_t> payload{};
};

/// Incremental decode result for one encoded frame stream.
struct ControlFrameViewDecodeResult final {
    bool frame_ready = false;
    ControlTransportStatus status = ControlTransportStatus::Ok;
    bool reply_ready = false;
    uint8_t reply_sequence = 0u;
    ControlFrameView frame{};
};

/// Encodes one logical frame into serial wire format.
bool encode_control_frame_into(
    const ControlFrameView& frame,
    std::span<uint8_t> raw_scratch,
    std::span<uint8_t> encoded_buffer,
    std::span<const uint8_t>* out_encoded
);
/// Returns worst-case encoded size for one payload length.
size_t encoded_control_frame_upper_bound(size_t payload_size);
/// Decodes one complete encoded frame into a borrowed logical view.
bool decode_control_frame_view(
    std::span<const uint8_t> encoded_frame,
    std::span<uint8_t> raw_scratch,
    ControlFrameViewDecodeResult* out_result
);

/// Incremental serial-frame decoder with inter-byte timeout handling.
class ControlFrameStreamDecoder final {
public:
    explicit ControlFrameStreamDecoder(
        uint64_t inter_byte_timeout_ms = 250u,
        size_t max_encoded_frame_bytes = kDefaultMaxEncodedControlFrameBytes
    );

    /// Pushes one byte and returns decode status when a frame boundary is reached.
    bool push_byte_view(uint8_t byte, uint64_t now_ms, ControlFrameViewDecodeResult* out_result);
    /// Discards stale partially received frame when timeout elapsed.
    void discard_stale(uint64_t now_ms);

private:
    void reset();

    uint64_t inter_byte_timeout_ms_ = 0u;
    size_t max_encoded_frame_bytes_ = 0u;
    uint64_t last_rx_ms_ = 0u;
    size_t encoded_frame_size_ = 0u;
    std::array<uint8_t, kDefaultMaxEncodedControlFrameBytes> encoded_frame_{};
    std::array<uint8_t, kDefaultMaxRawControlFrameBytes> raw_frame_{};
    bool overflowed_ = false;
};

}  // namespace prf::serial
