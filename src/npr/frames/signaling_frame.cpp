#include "npr/frames/signaling_frame.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "npr/callsign_codec.hpp"
#include "npr/protocol.hpp"

namespace npr::rf::frames {

namespace {

constexpr uint32_t kMaxReasonableIpSize = 4096u;
constexpr int16_t kMinReasonableTa = -2000;
constexpr int16_t kMaxReasonableTa = 20000;
constexpr size_t kConnectPayloadMinBytes = 69u;
constexpr size_t kWhoPayloadMinBytes = 69u;
constexpr size_t kConnectReqPayloadBytes = 21u;
constexpr size_t kConnectAckPayloadBytes = 59u;
constexpr size_t kConnectNackPayloadBytes = 33u;
constexpr size_t kDisconnectPayloadBytes = 17u;

SignalingElementKind kind_from_type(const uint8_t type) {
    switch (type) {
        case npr::protocol::signaling_type::kWho:
            return SignalingElementKind::Who;
        case npr::protocol::signaling_type::kConnectReq:
            return SignalingElementKind::ConnectReq;
        case npr::protocol::signaling_type::kConnectAck:
            return SignalingElementKind::ConnectAck;
        case npr::protocol::signaling_type::kConnectNack:
            return SignalingElementKind::ConnectNack;
        case npr::protocol::signaling_type::kDisconnectReq:
            return SignalingElementKind::DisconnectReq;
        case npr::protocol::signaling_type::kDisconnectAck:
            return SignalingElementKind::DisconnectAck;
        case npr::protocol::signaling_type::kEnd:
            return SignalingElementKind::End;
        default:
            return SignalingElementKind::Unknown;
    }
}

uint32_t read_u32_be(const uint8_t* const data) {
    if (data == nullptr) {
        return 0u;
    }
    return
        (static_cast<uint32_t>(data[0]) << 24u) |
        (static_cast<uint32_t>(data[1]) << 16u) |
        (static_cast<uint32_t>(data[2]) << 8u) |
        static_cast<uint32_t>(data[3]);
}

uint16_t read_u16_le(const uint8_t* const data) {
    if (data == nullptr) {
        return 0u;
    }
    return static_cast<uint16_t>(data[0] | (static_cast<uint16_t>(data[1]) << 8u));
}

void write_u32_be(uint8_t* const out, const uint32_t value) {
    if (out == nullptr) {
        return;
    }
    out[0] = static_cast<uint8_t>((value >> 24u) & 0xFFu);
    out[1] = static_cast<uint8_t>((value >> 16u) & 0xFFu);
    out[2] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
    out[3] = static_cast<uint8_t>(value & 0xFFu);
}

bool has_valid_end(const uint8_t* const decoded, const size_t decoded_size) {
    if (decoded == nullptr || decoded_size < 4u) {
        return false;
    }

    size_t pos = 2u;
    while ((pos + 1u) < decoded_size) {
        const uint8_t type = decoded[pos];
        const uint8_t len = decoded[pos + 1u];
        if (type == npr::protocol::signaling_type::kEnd && len == 0u) {
            return true;
        }
        const size_t next = pos + 2u + static_cast<size_t>(len);
        if (next > decoded_size) {
            return false;
        }
        pos = next;
    }
    return false;
}

bool next_tlv(
    const uint8_t* const decoded,
    const size_t decoded_size,
    size_t* const cursor,
    uint8_t* const out_type,
    uint8_t* const out_len,
    const uint8_t** const out_data
) {
    if (decoded == nullptr || cursor == nullptr || out_type == nullptr || out_len == nullptr || out_data == nullptr) {
        return false;
    }
    if ((*cursor + 1u) >= decoded_size) {
        return false;
    }
    const uint8_t type = decoded[*cursor];
    const uint8_t len = decoded[*cursor + 1u];
    const size_t next = *cursor + 2u + static_cast<size_t>(len);
    if (next > decoded_size) {
        return false;
    }
    *out_type = type;
    *out_len = len;
    *out_data = decoded + *cursor + 2u;
    *cursor = next;
    return true;
}

bool write_fec_frame(
    const NprFrameCodec& codec,
    const uint8_t* payload,
    const size_t payload_size,
    const bool top_flag,
    const uint8_t uplink_buffer_state,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (out_size != nullptr) {
        *out_size = 0u;
    }
    if (payload == nullptr || out_frame == nullptr || out_size == nullptr || payload_size == 0u) {
        return false;
    }

    std::array<uint8_t, 384u> fec{};
    size_t fec_size = 0u;
    if (!codec.encode(payload, payload_size, fec.data(), fec.size(), &fec_size)) {
        return false;
    }
    if (out_capacity < (fec_size + 1u)) {
        return false;
    }

    uint8_t tdma = static_cast<uint8_t>(uplink_buffer_state & npr::protocol::tdma::kLow5Mask);
    if (top_flag) {
        tdma |= npr::protocol::tdma::kTopMask;
    }
    out_frame[0u] = NprFrameCodec::with_even_parity_7bit(tdma);
    std::memcpy(out_frame + 1u, fec.data(), fec_size);
    *out_size = fec_size + 1u;
    return true;
}

bool write_downlink_fec_frame(
    const NprFrameCodec& codec,
    const uint8_t* payload,
    const size_t payload_size,
    const bool top_flag,
    const uint8_t frame_counter,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (out_size != nullptr) {
        *out_size = 0u;
    }
    if (payload == nullptr || out_frame == nullptr || out_size == nullptr || payload_size == 0u) {
        return false;
    }

    std::array<uint8_t, 384u> fec{};
    size_t fec_size = 0u;
    if (!codec.encode(payload, payload_size, fec.data(), fec.size(), &fec_size)) {
        return false;
    }
    if (out_capacity < (fec_size + 1u)) {
        return false;
    }

    uint8_t tdma = static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask | (frame_counter & npr::protocol::tdma::kLow5Mask));
    if (top_flag) {
        tdma |= npr::protocol::tdma::kTopMask;
    }
    out_frame[0u] = NprFrameCodec::with_even_parity_7bit(tdma);
    std::memcpy(out_frame + 1u, fec.data(), fec_size);
    *out_size = fec_size + 1u;
    return true;
}

}  // namespace

bool SignalingFrame::decode(const uint8_t* const decoded, const size_t decoded_size) {
    element_count_ = 0u;
    if (decoded == nullptr || decoded_size < 4u) {
        return false;
    }
    if (decoded[1u] != npr::protocol::proto_id::kSignaling) {
        return false;
    }
    if (!has_valid_end(decoded, decoded_size)) {
        return false;
    }

    size_t cursor = 2u;
    uint8_t type = 0u;
    uint8_t len = 0u;
    const uint8_t* data = nullptr;
    while (next_tlv(decoded, decoded_size, &cursor, &type, &len, &data)) {
        if (element_count_ >= elements_.size() || len > elements_[0].payload.size()) {
            return false;
        }

        SignalingElement elem{};
        elem.type = type;
        elem.length = len;
        elem.kind = kind_from_type(type);
        if (len > 0u) {
            std::memcpy(elem.payload.data(), data, len);
        }
        if (elem.kind == SignalingElementKind::Who) {
            elem.who_valid = parse_who_payload(data, len, &elem.who);
        }
        elements_[element_count_] = elem;
        ++element_count_;
        if (elem.kind == SignalingElementKind::End && elem.length == 0u) {
            break;
        }
    }
    return (element_count_ > 0u);
}

const SignalingElement* SignalingFrame::element_at(const size_t index) const {
    if (index >= element_count_) {
        return nullptr;
    }
    return &elements_[index];
}

bool SignalingFrame::parse_who_payload(const uint8_t* const data, const size_t data_size, WhoPayload* const out_payload) {
    if (data == nullptr || out_payload == nullptr || data_size != 30u) {
        return false;
    }

    WhoPayload parsed{};
    parsed.who_id = static_cast<uint8_t>(data[0] & npr::protocol::kClientIdMask);
    if (parsed.who_id != npr::protocol::kBroadcastClientId && parsed.who_id > npr::protocol::kMaxConnectedClientId) {
        return false;
    }
    std::memcpy(parsed.callsign_field.data(), data + 1u, parsed.callsign_field.size());
    parsed.ip_start = read_u32_be(data + 17u);
    parsed.ip_size = read_u32_be(data + 21u);
    parsed.rssi = data[25u];
    parsed.ber = read_u16_le(data + 26u);
    parsed.timing_advance = static_cast<int16_t>(read_u16_le(data + 28u));

    if (parsed.ip_start == 0u || parsed.ip_start == 0xFFFFFFFFu) {
        return false;
    }
    if (parsed.who_id == npr::protocol::kBroadcastClientId) {
        if (parsed.ip_size != 0u) {
            return false;
        }
    } else {
        if (parsed.ip_size == 0u || parsed.ip_size > kMaxReasonableIpSize) {
            return false;
        }
        if (parsed.timing_advance < kMinReasonableTa || parsed.timing_advance > kMaxReasonableTa) {
            return false;
        }
    }

    *out_payload = parsed;
    return true;
}

bool SignalingFrame::parse_connect_request_payload(
    const uint8_t* const data,
    const size_t data_size,
    ConnectRequestPayload* const out_payload
) {
    if (data == nullptr || out_payload == nullptr || data_size < kConnectReqPayloadBytes) {
        return false;
    }

    ConnectRequestPayload parsed{};
    std::memcpy(parsed.callsign_field.data(), data, parsed.callsign_field.size());
    parsed.requested_ip_size = read_u32_be(data + 16u);
    parsed.static_allocation = data[20u];
    if (parsed.requested_ip_size == 0u || parsed.requested_ip_size > kMaxReasonableIpSize) {
        return false;
    }
    *out_payload = parsed;
    return true;
}

bool SignalingFrame::append_who_tlv(
    uint8_t* const payload,
    const size_t payload_capacity,
    size_t* const payload_pos,
    const WhoPayload& who
) {
    if (payload == nullptr || payload_pos == nullptr) {
        return false;
    }

    constexpr size_t kWhoTlvTotalSize = 32u;
    if ((*payload_pos + kWhoTlvTotalSize) > payload_capacity) {
        return false;
    }

    const size_t pos = *payload_pos;
    payload[pos + 0u] = npr::protocol::signaling_type::kWho;
    payload[pos + 1u] = 30u;
    payload[pos + 2u] = who.who_id;
    std::memcpy(payload + pos + 3u, who.callsign_field.data(), who.callsign_field.size());
    write_u32_be(payload + pos + 19u, who.ip_start);
    write_u32_be(payload + pos + 23u, who.ip_size);
    payload[pos + 27u] = who.rssi;
    payload[pos + 28u] = static_cast<uint8_t>(who.ber & 0xFFu);
    payload[pos + 29u] = static_cast<uint8_t>((who.ber >> 8u) & 0xFFu);
    payload[pos + 30u] = static_cast<uint8_t>(who.timing_advance & 0xFF);
    payload[pos + 31u] = static_cast<uint8_t>((static_cast<uint16_t>(who.timing_advance) >> 8u) & 0xFFu);
    *payload_pos += kWhoTlvTotalSize;
    return true;
}

const char* SignalingFrame::nack_reason_name(const uint8_t reason) {
    switch (reason) {
        case npr::protocol::nack_reason::kNotEnoughIps:
            return "not-enough-ips";
        case npr::protocol::nack_reason::kMaxClientsReached:
            return "max-clients";
        default:
            return "unknown";
    }
}

bool SignalingFrame::encode(
    const NprFrameCodec& codec,
    const SignalingConnectRequestEncodeInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (input.identity.callsign_prefix == nullptr || input.identity.callsign_suffix == nullptr) {
        return false;
    }

    std::array<uint8_t, 300u> payload{};
    payload[0u] = NprFrameCodec::with_even_parity_7bit(input.identity.client_id);
    payload[1u] = npr::protocol::proto_id::kSignaling;
    payload[2u] = npr::protocol::signaling_type::kConnectReq;
    payload[3u] = 21u;
    build_callsign_field(input.identity.callsign_prefix, input.identity.callsign_suffix, payload.data() + 4u);

    const uint32_t req_ip_size = (input.requested_ip_size < input.min_requested_ip_size)
        ? input.min_requested_ip_size
        : input.requested_ip_size;
    write_u32_be(payload.data() + 20u, req_ip_size);
    payload[24u] = 0x00u;
    payload[25u] = npr::protocol::signaling_type::kEnd;
    payload[26u] = 0x00u;

    size_t payload_size = 27u;
    if (payload_size < kConnectPayloadMinBytes) {
        payload_size = kConnectPayloadMinBytes;
    }
    return write_fec_frame(
        codec,
        payload.data(),
        payload_size,
        input.top_flag,
        input.uplink_buffer_state,
        out_frame,
        out_capacity,
        out_size
    );
}

bool SignalingFrame::encode(
    const NprFrameCodec& codec,
    const SignalingWhoEncodeInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (input.identity.callsign_prefix == nullptr || input.identity.callsign_suffix == nullptr) {
        return false;
    }
    const NprNetworkConfig& cfg = input.network_config;
    if (!cfg.valid || cfg.ip_start == 0u || cfg.ip_size == 0u || cfg.modem_ip == 0u || cfg.modem_ip == 0xFFFFFFFFu) {
        return false;
    }

    std::array<uint8_t, 300u> payload{};
    payload[0u] = NprFrameCodec::with_even_parity_7bit(input.identity.client_id);
    payload[1u] = npr::protocol::proto_id::kSignaling;
    size_t payload_size = 2u;

    uint8_t self_callsign_field[16]{};
    build_callsign_field(input.identity.callsign_prefix, input.identity.callsign_suffix, self_callsign_field);
    WhoPayload self_who{};
    self_who.who_id = input.identity.client_id;
    std::memcpy(self_who.callsign_field.data(), self_callsign_field, sizeof(self_callsign_field));
    self_who.ip_start = cfg.ip_start;
    self_who.ip_size = cfg.ip_size;
    self_who.rssi = input.downlink_rssi_valid ? input.downlink_rssi : 0u;
    self_who.ber = 0u;
    self_who.timing_advance = 0;
    if (!append_who_tlv(payload.data(), payload.size(), &payload_size, self_who)) {
        return false;
    }

    WhoPayload master_who{};
    master_who.who_id = npr::protocol::kBroadcastClientId;
    std::memcpy(master_who.callsign_field.data(), cfg.master_callsign_field.data(), cfg.master_callsign_field.size());
    master_who.ip_start = cfg.modem_ip;
    master_who.ip_size = 0u;
    master_who.rssi = 0u;
    master_who.ber = 0u;
    master_who.timing_advance = 0;
    if (!append_who_tlv(payload.data(), payload.size(), &payload_size, master_who)) {
        return false;
    }

    if ((payload_size + 2u) > payload.size()) {
        return false;
    }
    payload[payload_size++] = npr::protocol::signaling_type::kEnd;
    payload[payload_size++] = 0u;
    if (payload_size < kWhoPayloadMinBytes) {
        payload_size = kWhoPayloadMinBytes;
    }
    return write_fec_frame(
        codec,
        payload.data(),
        payload_size,
        input.top_flag,
        input.uplink_buffer_state,
        out_frame,
        out_capacity,
        out_size
    );
}

bool SignalingFrame::encode(
    const NprFrameCodec& codec,
    const SignalingConnectAckEncodeInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (
        input.client_callsign_field == nullptr ||
        input.master_callsign_field == nullptr ||
        input.assigned_client_id > npr::protocol::kMaxConnectedClientId ||
        input.ip_start == 0u ||
        input.ip_size == 0u ||
        input.modem_ip == 0u ||
        input.modem_ip == 0xFFFFFFFFu
    ) {
        return false;
    }

    std::array<uint8_t, 96u> payload{};
    payload[0u] = NprFrameCodec::with_even_parity_7bit(npr::protocol::kBroadcastClientId);
    payload[1u] = npr::protocol::proto_id::kSignaling;
    payload[2u] = npr::protocol::signaling_type::kConnectAck;
    payload[3u] = static_cast<uint8_t>(kConnectAckPayloadBytes);
    payload[4u] = static_cast<uint8_t>(input.assigned_client_id & npr::protocol::kClientIdMask);
    std::memcpy(payload.data() + 5u, input.client_callsign_field, 16u);
    write_u32_be(payload.data() + 21u, input.ip_start);
    write_u32_be(payload.data() + 25u, input.ip_size);
    std::memcpy(payload.data() + 29u, input.master_callsign_field, 16u);
    write_u32_be(payload.data() + 45u, input.modem_ip);
    write_u32_be(payload.data() + 49u, input.subnet_mask);
    payload[53u] = input.default_route_active ? 1u : 0u;
    write_u32_be(payload.data() + 54u, input.default_route);
    payload[58u] = input.dns_active ? 1u : 0u;
    write_u32_be(payload.data() + 59u, input.dns_value);
    payload[63u] = npr::protocol::signaling_type::kEnd;
    payload[64u] = 0u;

    if (65u > kConnectPayloadMinBytes) {
        return false;
    }
    return write_downlink_fec_frame(
        codec,
        payload.data(),
        kConnectPayloadMinBytes,
        input.top_flag,
        input.frame_counter,
        out_frame,
        out_capacity,
        out_size
    );
}

bool SignalingFrame::encode(
    const NprFrameCodec& codec,
    const SignalingConnectNackEncodeInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (input.client_callsign_field == nullptr || input.master_callsign_field == nullptr) {
        return false;
    }

    std::array<uint8_t, 80u> payload{};
    payload[0u] = NprFrameCodec::with_even_parity_7bit(npr::protocol::kBroadcastClientId);
    payload[1u] = npr::protocol::proto_id::kSignaling;
    payload[2u] = npr::protocol::signaling_type::kConnectNack;
    payload[3u] = static_cast<uint8_t>(kConnectNackPayloadBytes);
    std::memcpy(payload.data() + 4u, input.client_callsign_field, 16u);
    payload[20u] = input.reason;
    std::memcpy(payload.data() + 21u, input.master_callsign_field, 16u);
    payload[37u] = npr::protocol::signaling_type::kEnd;
    payload[38u] = 0u;

    return write_downlink_fec_frame(
        codec,
        payload.data(),
        kConnectPayloadMinBytes,
        input.top_flag,
        input.frame_counter,
        out_frame,
        out_capacity,
        out_size
    );
}

bool SignalingFrame::encode(
    const NprFrameCodec& codec,
    const SignalingMasterWhoEncodeInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (input.master_callsign_field == nullptr || input.master_ip == 0u || input.master_ip == 0xFFFFFFFFu) {
        return false;
    }

    std::array<uint8_t, 96u> payload{};
    payload[0u] = NprFrameCodec::with_even_parity_7bit(npr::protocol::kBroadcastClientId);
    payload[1u] = npr::protocol::proto_id::kSignaling;
    size_t pos = 2u;

    WhoPayload master_who{};
    master_who.who_id = npr::protocol::kBroadcastClientId;
    std::memcpy(master_who.callsign_field.data(), input.master_callsign_field, master_who.callsign_field.size());
    master_who.ip_start = input.master_ip;
    master_who.ip_size = 0u;
    master_who.rssi = 0u;
    master_who.ber = 0u;
    master_who.timing_advance = 0;
    if (!append_who_tlv(payload.data(), payload.size(), &pos, master_who)) {
        return false;
    }

    payload[pos++] = npr::protocol::signaling_type::kEnd;
    payload[pos++] = 0u;
    if (pos < kWhoPayloadMinBytes) {
        pos = kWhoPayloadMinBytes;
    }

    return write_downlink_fec_frame(
        codec,
        payload.data(),
        pos,
        input.top_flag,
        input.frame_counter,
        out_frame,
        out_capacity,
        out_size
    );
}

bool SignalingFrame::encode(
    const NprFrameCodec& codec,
    const SignalingDisconnectRequestEncodeInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (input.identity.callsign_prefix == nullptr || input.identity.callsign_suffix == nullptr) {
        return false;
    }
    if (input.identity.client_id > npr::protocol::kMaxConnectedClientId) {
        return false;
    }

    std::array<uint8_t, 96u> payload{};
    payload[0u] = NprFrameCodec::with_even_parity_7bit(input.identity.client_id);
    payload[1u] = npr::protocol::proto_id::kSignaling;
    payload[2u] = npr::protocol::signaling_type::kDisconnectReq;
    payload[3u] = static_cast<uint8_t>(kDisconnectPayloadBytes);
    payload[4u] = static_cast<uint8_t>(input.identity.client_id & npr::protocol::kClientIdMask);
    build_callsign_field(input.identity.callsign_prefix, input.identity.callsign_suffix, payload.data() + 5u);
    payload[21u] = npr::protocol::signaling_type::kEnd;
    payload[22u] = 0u;

    size_t payload_size = 23u;
    if (payload_size < kConnectPayloadMinBytes) {
        payload_size = kConnectPayloadMinBytes;
    }
    return write_fec_frame(
        codec,
        payload.data(),
        payload_size,
        input.top_flag,
        input.uplink_buffer_state,
        out_frame,
        out_capacity,
        out_size
    );
}

bool SignalingFrame::encode(
    const NprFrameCodec& codec,
    const SignalingDisconnectAckEncodeInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (input.client_callsign_field == nullptr || input.assigned_client_id > npr::protocol::kMaxConnectedClientId) {
        return false;
    }

    std::array<uint8_t, 96u> payload{};
    payload[0u] = NprFrameCodec::with_even_parity_7bit(npr::protocol::kBroadcastClientId);
    payload[1u] = npr::protocol::proto_id::kSignaling;
    payload[2u] = npr::protocol::signaling_type::kDisconnectAck;
    payload[3u] = static_cast<uint8_t>(kDisconnectPayloadBytes);
    payload[4u] = static_cast<uint8_t>(input.assigned_client_id & npr::protocol::kClientIdMask);
    std::memcpy(payload.data() + 5u, input.client_callsign_field, 16u);
    payload[21u] = npr::protocol::signaling_type::kEnd;
    payload[22u] = 0u;

    return write_downlink_fec_frame(
        codec,
        payload.data(),
        kConnectPayloadMinBytes,
        input.top_flag,
        input.frame_counter,
        out_frame,
        out_capacity,
        out_size
    );
}

}  // namespace npr::rf::frames
