#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "npr/common/frame_codec.hpp"

namespace npr::rf::frames {

/// High-level classification of decoded NPR frame payload.
enum class FrameKind : uint8_t {
    Invalid = 0u,
    Ipv4,
    Signaling,
    TdmaAllocation,
    NullFrame,
    Unsupported,
};

/// Normalized decode result used by MAC processing.
struct DecodedFrame final {
    /// Parsed frame family.
    FrameKind kind = FrameKind::Invalid;
    /// `true` when source frame direction bit marks downlink.
    bool is_downlink = false;
    /// `true` when TDMA header carried the TOP/sync flag.
    bool top_flag = false;
    /// Raw low-5 TDMA value.
    ///
    /// For uplink frames this is the sender-advertised buffer/demand state.
    /// For downlink frames this carries the master frame counter.
    uint8_t tdma_low5 = 0u;
    /// Source client id extracted from frame header.
    uint8_t source_client_id = 0u;
    /// Protocol id from decoded payload byte 0.
    uint8_t protocol_id = 0u;
    /// `true` when frame is addressed to local client.
    bool addressed_to_local = false;
    /// `true` when frame should be kept for diagnostics/observation even if not addressed.
    bool keep_for_observation = false;
    /// Decoded payload bytes (without on-air FEC envelope).
    std::array<uint8_t, 384u> decoded{};
    /// Valid size in @p decoded.
    size_t decoded_size = 0u;
};

/// Decodes on-air NPR frames and classifies them for MAC layer.
class FrameDecoder final {
public:
    FrameDecoder() = default;
    explicit FrameDecoder(const NprFrameCodec* codec) : codec_(codec) {}

    /// Binds codec used for FEC/parity decode.
    void bind_codec(const NprFrameCodec* codec) { codec_ = codec; }

    /// Decodes one raw packet captured from PHY and classifies target semantics.
    /// @param packet On-air bytes including TDMA/client-id header.
    /// @param packet_size Number of bytes in @p packet.
    /// @param local_client_id Current local client id.
    /// @param local_connected Whether local side is already connected.
    /// @param out_frame Output normalized decode structure.
    /// @return `true` when packet was syntactically decoded.
    bool decode(
        const uint8_t* packet,
        size_t packet_size,
        uint8_t local_client_id,
        bool local_connected,
        DecodedFrame* out_frame
    ) const;

private:
    const NprFrameCodec* codec_ = nullptr;
};

}  // namespace npr::rf::frames
