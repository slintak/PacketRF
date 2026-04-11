#include "npr/common/frame_codec.hpp"

#include <bit>

namespace {

constexpr uint8_t kFecFieldCount = 4;

uint8_t compute_field_crc(const uint8_t* input, const size_t field_start, const size_t field_len_plus_crc) {
    uint8_t crc = 0;
    for (size_t i = 0; i < field_len_plus_crc; ++i) {
        crc ^= input[field_start + i];
    }
    return crc;
}

}  // namespace

namespace npr::rf {

NprFrameCodec::NprFrameCodec(IFrameCodecDiagnostics* diagnostics)
    : diagnostics_(diagnostics) {}

void NprFrameCodec::set_diagnostics(IFrameCodecDiagnostics* diagnostics) {
    diagnostics_ = diagnostics;
}

uint8_t NprFrameCodec::with_even_parity_7bit(const uint8_t value_7bit) {
    const uint8_t low_bits = value_7bit & 0x7Fu;
    const uint8_t parity_bit = (std::popcount(low_bits) & 0x01u) != 0u ? 0x80u : 0x00u;
    return static_cast<uint8_t>(low_bits | parity_bit);
}

bool NprFrameCodec::has_even_parity(const uint8_t byte) {
    return (std::popcount(byte) & 0x01u) == 0u;
}

bool NprFrameCodec::validate_header_bytes(const uint8_t tdma_byte, const uint8_t client_id_byte) const {
    const bool tdma_ok = has_even_parity(tdma_byte);
    const bool client_ok = has_even_parity(client_id_byte);
    if (diagnostics_ != nullptr) {
        if (!tdma_ok) {
            diagnostics_->increment_parity_drop_tdma();
        }
        if (!client_ok) {
            diagnostics_->increment_parity_drop_client_id();
        }
    }
    return tdma_ok && client_ok;
}

size_t NprFrameCodec::encoded_size(const size_t payload_size) {
    if (payload_size == 0) {
        return 0;
    }
    const size_t single_block = (payload_size + 2u) / 3u;
    return kFecFieldCount * (single_block + 1u);
}

bool NprFrameCodec::encode(
    const uint8_t* input,
    const size_t input_size,
    uint8_t* output,
    const size_t output_capacity,
    size_t* output_size
) const {
    if (output_size != nullptr) {
        *output_size = 0;
    }
    if (input == nullptr || output == nullptr || output_size == nullptr || input_size == 0) {
        return false;
    }

    const size_t single_block = (input_size + 2u) / 3u;
    const size_t single_block_plus_crc = single_block + 1u;
    const size_t encoded_size = kFecFieldCount * single_block_plus_crc;
    if (output_capacity < encoded_size) {
        return false;
    }

    uint8_t crc1 = 0;
    uint8_t crc2 = 0;
    uint8_t crc3 = 0;
    uint8_t crc4 = 0;
    for (size_t i = 0; i < single_block; ++i) {
        const size_t idx1 = i;
        const size_t idx2 = single_block + i;
        const size_t idx3 = (2u * single_block) + i;
        const uint8_t f1 = (idx1 < input_size) ? input[idx1] : 0u;
        const uint8_t f2 = (idx2 < input_size) ? input[idx2] : 0u;
        const uint8_t f3 = (idx3 < input_size) ? input[idx3] : 0u;
        const uint8_t f4 = static_cast<uint8_t>(f1 ^ f2 ^ f3);

        crc1 ^= f1;
        crc2 ^= f2;
        crc3 ^= f3;
        crc4 ^= f4;

        output[i] = f1;
        output[single_block_plus_crc + i] = f2;
        output[(2u * single_block_plus_crc) + i] = f3;
        output[(3u * single_block_plus_crc) + i] = f4;
    }

    output[single_block] = crc1;
    output[(2u * single_block) + 1u] = crc2;
    output[(3u * single_block) + 2u] = crc3;
    output[(4u * single_block) + 3u] = crc4;

    *output_size = encoded_size;
    if (diagnostics_ != nullptr) {
        diagnostics_->increment_tx_frames();
    }
    return true;
}

FecDecodeResult NprFrameCodec::decode(
    const uint8_t* input,
    const size_t input_size,
    uint8_t* output,
    const size_t output_capacity
) const {
    if (input == nullptr || output == nullptr || input_size < 8u || (input_size % kFecFieldCount) != 0u) {
        return {false, 0, 0};
    }

    const size_t single_block_plus_crc = input_size / kFecFieldCount;
    if (single_block_plus_crc == 0u) {
        return {false, 0, 0};
    }
    const size_t single_block = single_block_plus_crc - 1u;
    const size_t decoded_size = 3u * single_block;
    if (decoded_size == 0u || output_capacity < decoded_size) {
        return {false, 0, 0};
    }

    const size_t field1_start = 0u;
    const size_t field2_start = single_block_plus_crc;
    const size_t field3_start = 2u * single_block_plus_crc;
    const size_t field4_start = 3u * single_block_plus_crc;
    const uint8_t crc_check_1 = compute_field_crc(input, field1_start, single_block_plus_crc);
    const uint8_t crc_check_2 = compute_field_crc(input, field2_start, single_block_plus_crc);
    const uint8_t crc_check_3 = compute_field_crc(input, field3_start, single_block_plus_crc);
    const uint8_t crc_check_4 = compute_field_crc(input, field4_start, single_block_plus_crc);

    uint8_t error_count = 0;
    if (crc_check_1 != 0u) {
        ++error_count;
    }
    if (crc_check_2 != 0u) {
        ++error_count;
    }
    if (crc_check_3 != 0u) {
        ++error_count;
    }
    if (crc_check_4 != 0u) {
        ++error_count;
    }

    if (error_count > 1u) {
        if (diagnostics_ != nullptr) {
            diagnostics_->increment_fec_drop();
        }
        return {false, error_count, 0};
    }

    for (size_t i = 0; i < single_block; ++i) {
        const uint8_t f1 = input[field1_start + i];
        const uint8_t f2 = input[field2_start + i];
        const uint8_t f3 = input[field3_start + i];
        const uint8_t f4 = input[field4_start + i];

        output[i] = (crc_check_1 == 0u) ? f1 : static_cast<uint8_t>(f2 ^ f3 ^ f4);
        output[single_block + i] = (crc_check_2 == 0u) ? f2 : static_cast<uint8_t>(f1 ^ f3 ^ f4);
        output[(2u * single_block) + i] = (crc_check_3 == 0u) ? f3 : static_cast<uint8_t>(f1 ^ f2 ^ f4);
    }

    if (diagnostics_ != nullptr) {
        diagnostics_->increment_rx_frames();
    }
    return {true, error_count, decoded_size};
}

}  // namespace npr::rf
