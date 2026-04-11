#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "npr/common/frame_codec.hpp"
#include "npr/network_config.hpp"

namespace npr::rf::frames {

/// Common identity values used by uplink signaling builders.
struct UplinkIdentity final {
    uint8_t client_id = 0u;
    const uint8_t* callsign_prefix = nullptr;
    const char* callsign_suffix = nullptr;
};

/// Parsed WHO element payload.
struct WhoPayload final {
    uint8_t who_id = 0u;
    std::array<uint8_t, 16u> callsign_field{};
    uint32_t ip_start = 0u;
    uint32_t ip_size = 0u;
    uint8_t rssi = 0u;
    uint16_t ber = 0u;
    int16_t timing_advance = 0;
};

/// Inputs for building WHO signaling frame.
struct SignalingWhoEncodeInput final {
    UplinkIdentity identity{};
    NprNetworkConfig network_config{};
    bool downlink_rssi_valid = false;
    uint8_t downlink_rssi = 0u;
    bool top_flag = false;
    uint8_t uplink_buffer_state = 0u;
};

/// Inputs for building CONNECT_REQ signaling frame.
struct SignalingConnectRequestEncodeInput final {
    UplinkIdentity identity{};
    uint32_t requested_ip_size = 0u;
    uint32_t min_requested_ip_size = 0u;
    bool top_flag = false;
    uint8_t uplink_buffer_state = 0u;
};

/// Parsed CONNECT_REQ signaling payload.
struct ConnectRequestPayload final {
    std::array<uint8_t, 16u> callsign_field{};
    uint32_t requested_ip_size = 0u;
    uint8_t static_allocation = 0u;
};

/// Inputs for building downlink CONNECT_ACK signaling frame.
struct SignalingConnectAckEncodeInput final {
    uint8_t assigned_client_id = 0u;
    const uint8_t* client_callsign_field = nullptr;
    const uint8_t* master_callsign_field = nullptr;
    uint32_t ip_start = 0u;
    uint32_t ip_size = 0u;
    uint32_t modem_ip = 0u;
    uint32_t subnet_mask = 0u;
    bool default_route_active = false;
    uint32_t default_route = 0u;
    bool dns_active = false;
    uint32_t dns_value = 0u;
    bool top_flag = false;
    uint8_t frame_counter = 0u;
};

/// Inputs for building downlink CONNECT_NACK signaling frame.
struct SignalingConnectNackEncodeInput final {
    const uint8_t* client_callsign_field = nullptr;
    const uint8_t* master_callsign_field = nullptr;
    uint8_t reason = 0u;
    bool top_flag = false;
    uint8_t frame_counter = 0u;
};

/// Inputs for building one downlink master WHO signaling frame.
struct SignalingMasterWhoEncodeInput final {
    const uint8_t* master_callsign_field = nullptr;
    uint32_t master_ip = 0u;
    bool top_flag = false;
    uint8_t frame_counter = 0u;
};

/// Inputs for building uplink DISCONNECT_REQ signaling frame.
struct SignalingDisconnectRequestEncodeInput final {
    UplinkIdentity identity{};
    bool top_flag = false;
    uint8_t uplink_buffer_state = 0u;
};

/// Inputs for building downlink DISCONNECT_ACK signaling frame.
struct SignalingDisconnectAckEncodeInput final {
    uint8_t assigned_client_id = 0u;
    const uint8_t* client_callsign_field = nullptr;
    bool top_flag = false;
    uint8_t frame_counter = 0u;
};

/// Supported signaling TLV element kinds.
enum class SignalingElementKind : uint8_t {
    Unknown = 0u,
    Who,
    ConnectReq,
    ConnectAck,
    ConnectNack,
    DisconnectReq,
    DisconnectAck,
    End,
};

/// Generic parsed signaling TLV element.
struct SignalingElement final {
    SignalingElementKind kind = SignalingElementKind::Unknown;
    uint8_t type = 0u;
    uint8_t length = 0u;
    std::array<uint8_t, 64u> payload{};
    WhoPayload who{};
    bool who_valid = false;
};

/// Encoder/decoder for signaling payload (protocol-id `kSignaling`).
class SignalingFrame final {
public:
    static constexpr size_t kMaxElements = 16u;

    /// Parses decoded signaling payload into internal TLV list.
    bool decode(const uint8_t* decoded, size_t decoded_size);
    /// Number of parsed TLV elements.
    size_t element_count() const { return element_count_; }
    /// Returns element at index or `nullptr` if out of range.
    const SignalingElement* element_at(size_t index) const;

    /// Parses WHO TLV payload body into structured representation.
    static bool parse_who_payload(const uint8_t* data, size_t data_size, WhoPayload* out_payload);
    /// Parses CONNECT_REQ TLV payload body into structured representation.
    static bool parse_connect_request_payload(const uint8_t* data, size_t data_size, ConnectRequestPayload* out_payload);
    /// Appends WHO TLV into signaling payload buffer.
    /// @param payload Destination buffer.
    /// @param payload_capacity Capacity of @p payload.
    /// @param payload_pos In/out write cursor.
    /// @return `true` when append succeeded.
    static bool append_who_tlv(uint8_t* payload, size_t payload_capacity, size_t* payload_pos, const WhoPayload& who);
    /// Returns readable label for CONNECT_NACK reason.
    static const char* nack_reason_name(uint8_t reason);

    /// Builds full on-air CONNECT_REQ signaling frame.
    static bool encode(
        const NprFrameCodec& codec,
        const SignalingConnectRequestEncodeInput& input,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );

    /// Builds full on-air WHO signaling frame.
    static bool encode(
        const NprFrameCodec& codec,
        const SignalingWhoEncodeInput& input,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );

    /// Builds full on-air downlink CONNECT_ACK signaling frame.
    static bool encode(
        const NprFrameCodec& codec,
        const SignalingConnectAckEncodeInput& input,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );

    /// Builds full on-air downlink CONNECT_NACK signaling frame.
    static bool encode(
        const NprFrameCodec& codec,
        const SignalingConnectNackEncodeInput& input,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );

    /// Builds full on-air downlink signaling frame containing master WHO entry.
    static bool encode(
        const NprFrameCodec& codec,
        const SignalingMasterWhoEncodeInput& input,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );

    /// Builds full on-air DISCONNECT_REQ signaling frame.
    static bool encode(
        const NprFrameCodec& codec,
        const SignalingDisconnectRequestEncodeInput& input,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );

    /// Builds full on-air downlink DISCONNECT_ACK signaling frame.
    static bool encode(
        const NprFrameCodec& codec,
        const SignalingDisconnectAckEncodeInput& input,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );

private:
    std::array<SignalingElement, kMaxElements> elements_{};
    size_t element_count_ = 0u;
};

}  // namespace npr::rf::frames
