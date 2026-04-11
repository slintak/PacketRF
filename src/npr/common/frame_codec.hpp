#pragma once

#include <cstddef>
#include <cstdint>

namespace npr::rf {

/// Narrow diagnostics sink used by the low-level NPR frame codec.
///
/// The codec needs only a few transport-level counters. Keeping this contract
/// separate avoids coupling `common/` helpers to the concrete `stats/`
/// implementation.
class IFrameCodecDiagnostics {
public:
    virtual ~IFrameCodecDiagnostics() = default;

    virtual void increment_tx_frames(uint32_t delta = 1) = 0;
    virtual void increment_rx_frames(uint32_t delta = 1) = 0;
    virtual void increment_fec_drop(uint32_t delta = 1) = 0;
    virtual void increment_parity_drop_tdma(uint32_t delta = 1) = 0;
    virtual void increment_parity_drop_client_id(uint32_t delta = 1) = 0;
};

/// Result of one NPR FEC decode attempt.
///
/// The codec operates on the on-air four-field parity/FEC format used by NPR
/// framing. Decode reports whether recovery was successful, how many fields
/// were known-bad, and how many decoded payload bytes were produced.
struct FecDecodeResult final {
    bool ok;
    uint8_t block_error_count;
    size_t decoded_size;
};

/// Low-level NPR parity/FEC codec shared by runtime, PHY, MAC, and frame builders.
///
/// This helper is intentionally placed in `common/` rather than `frames/`
/// because it does not encode protocol semantics such as signaling, TDMA, or
/// IPv4 layout. It only handles the transport-neutral byte-level NPR parity
/// and FEC envelope.
class NprFrameCodec final {
public:
    explicit NprFrameCodec(IFrameCodecDiagnostics* diagnostics = nullptr);

    /// Updates diagnostics sink used for parity/FEC counters.
    void set_diagnostics(IFrameCodecDiagnostics* diagnostics);

    /// Adds parity bit to a 7-bit value so the output byte has even parity.
    static uint8_t with_even_parity_7bit(uint8_t value_7bit);
    /// Returns `true` when the provided byte has even parity.
    static bool has_even_parity(uint8_t byte);
    /// Validates the NPR TDMA/client-id header byte pair.
    bool validate_header_bytes(uint8_t tdma_byte, uint8_t client_id_byte) const;

    /// Computes encoded on-air size for a decoded payload.
    static size_t encoded_size(size_t payload_size);
    /// Encodes decoded payload bytes into NPR on-air FEC layout.
    bool encode(
        const uint8_t* input,
        size_t input_size,
        uint8_t* output,
        size_t output_capacity,
        size_t* output_size
    ) const;
    /// Decodes NPR on-air FEC layout into payload bytes.
    FecDecodeResult decode(
        const uint8_t* input,
        size_t input_size,
        uint8_t* output,
        size_t output_capacity
    ) const;

private:
    IFrameCodecDiagnostics* diagnostics_;
};

}  // namespace npr::rf
