#include "serial/control_protocol.hpp"

#include <algorithm>
#include <cstring>

namespace prf::serial {
namespace {

constexpr size_t kHeaderSize = 9u;
constexpr size_t kCrcSize = 4u;
constexpr size_t kMinimumRawFrameSize = kHeaderSize + kCrcSize;

bool is_valid_transport_status(const uint8_t raw) {
    switch (static_cast<ControlTransportStatus>(raw)) {
        case ControlTransportStatus::Ok:
        case ControlTransportStatus::InvalidFrame:
        case ControlTransportStatus::BadCrc:
        case ControlTransportStatus::BadLength:
        case ControlTransportStatus::UnsupportedVersion:
        case ControlTransportStatus::UnsupportedKind:
        case ControlTransportStatus::InternalError:
            return true;
    }
    return false;
}

bool is_valid_response_code(const uint8_t raw) {
    switch (static_cast<ControlResponseCode>(raw)) {
        case ControlResponseCode::Ok:
        case ControlResponseCode::Changed:
        case ControlResponseCode::InvalidRequest:
        case ControlResponseCode::Unauthorized:
        case ControlResponseCode::NotFound:
        case ControlResponseCode::ServiceUnavailable:
        case ControlResponseCode::Busy:
            return true;
    }
    return false;
}

uint16_t read_u16_le(const std::span<const uint8_t> bytes, const size_t offset) {
    return static_cast<uint16_t>(bytes[offset]) |
        static_cast<uint16_t>(static_cast<uint16_t>(bytes[offset + 1u]) << 8u);
}

uint32_t read_u32_le(const std::span<const uint8_t> bytes, const size_t offset) {
    return static_cast<uint32_t>(bytes[offset]) |
        (static_cast<uint32_t>(bytes[offset + 1u]) << 8u) |
        (static_cast<uint32_t>(bytes[offset + 2u]) << 16u) |
        (static_cast<uint32_t>(bytes[offset + 3u]) << 24u);
}

bool append_u16_le(const std::span<uint8_t> out, size_t* const cursor, const uint16_t value) {
    if (cursor == nullptr || *cursor > out.size() || out.size() - *cursor < 2u) {
        return false;
    }
    out[*cursor] = static_cast<uint8_t>(value & 0xFFu);
    out[*cursor + 1u] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
    *cursor += 2u;
    return true;
}

bool append_u32_le(const std::span<uint8_t> out, size_t* const cursor, const uint32_t value) {
    if (cursor == nullptr || *cursor > out.size() || out.size() - *cursor < 4u) {
        return false;
    }
    out[*cursor] = static_cast<uint8_t>(value & 0xFFu);
    out[*cursor + 1u] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
    out[*cursor + 2u] = static_cast<uint8_t>((value >> 16u) & 0xFFu);
    out[*cursor + 3u] = static_cast<uint8_t>((value >> 24u) & 0xFFu);
    *cursor += 4u;
    return true;
}

uint32_t crc32(const std::span<const uint8_t> bytes) {
    uint32_t crc = 0xFFFFFFFFu;
    for (const uint8_t byte : bytes) {
        crc ^= static_cast<uint32_t>(byte);
        for (int bit = 0; bit < 8; ++bit) {
            const uint32_t mask = static_cast<uint32_t>(-(static_cast<int32_t>(crc & 1u)));
            crc = (crc >> 1u) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

bool cobs_encode(
    const std::span<const uint8_t> input,
    const std::span<uint8_t> out,
    std::span<const uint8_t>* const out_encoded
) {
    if (out_encoded == nullptr || out.empty()) {
        return false;
    }

    size_t used = 1u;
    size_t code_index = 0u;
    uint8_t code = 1u;
    out[0] = 0u;

    for (const uint8_t byte : input) {
        if (byte == 0u) {
            out[code_index] = code;
            if (used >= out.size()) {
                return false;
            }
            code_index = used;
            out[used++] = 0u;
            code = 1u;
            continue;
        }

        if (used >= out.size()) {
            return false;
        }
        out[used++] = byte;
        ++code;
        if (code == 0xFFu) {
            out[code_index] = code;
            if (used >= out.size()) {
                return false;
            }
            code_index = used;
            out[used++] = 0u;
            code = 1u;
        }
    }

    out[code_index] = code;
    *out_encoded = out.first(used);
    return true;
}

bool cobs_decode(
    const std::span<const uint8_t> input,
    const std::span<uint8_t> out,
    std::span<const uint8_t>* const out_decoded
) {
    if (out_decoded == nullptr) {
        return false;
    }

    size_t index = 0u;
    size_t used = 0u;
    while (index < input.size()) {
        const uint8_t code = input[index++];
        if (code == 0u) {
            return false;
        }

        const size_t copy_count = static_cast<size_t>(code - 1u);
        if ((index + copy_count) > input.size() || used > out.size() || out.size() - used < copy_count) {
            return false;
        }

        std::memcpy(out.data() + used, input.data() + index, copy_count);
        used += copy_count;
        index += copy_count;

        if (code != 0xFFu && index < input.size()) {
            if (used >= out.size()) {
                return false;
            }
            out[used++] = 0u;
        }
    }

    *out_decoded = out.first(used);
    return true;
}

}  // namespace

bool encode_control_frame_into(
    const ControlFrameView& frame,
    const std::span<uint8_t> raw_scratch,
    const std::span<uint8_t> encoded_buffer,
    std::span<const uint8_t>* const out_encoded
) {
    if (out_encoded == nullptr || frame.payload.size() > 0xFFFFu || encoded_buffer.empty()) {
        return false;
    }

    const size_t raw_size = kHeaderSize + frame.payload.size() + kCrcSize;
    if (raw_size > raw_scratch.size() || encoded_control_frame_upper_bound(frame.payload.size()) > encoded_buffer.size()) {
        return false;
    }

    size_t raw_used = 0u;
    raw_scratch[raw_used++] = kControlProtocolVersion;
    raw_scratch[raw_used++] = static_cast<uint8_t>(frame.kind);
    raw_scratch[raw_used++] = frame.sequence;
    raw_scratch[raw_used++] = static_cast<uint8_t>(frame.transport_status);
    raw_scratch[raw_used++] = static_cast<uint8_t>(frame.response_code);
    if (!append_u16_le(raw_scratch, &raw_used, frame.has_content_format ? frame.content_format : kContentFormatAbsent) ||
        !append_u16_le(raw_scratch, &raw_used, static_cast<uint16_t>(frame.payload.size())) ||
        raw_scratch.size() - raw_used < frame.payload.size()) {
        return false;
    }

    std::memcpy(raw_scratch.data() + raw_used, frame.payload.data(), frame.payload.size());
    raw_used += frame.payload.size();
    const uint32_t crc = crc32(raw_scratch.first(raw_used));
    if (!append_u32_le(raw_scratch, &raw_used, crc)) {
        return false;
    }

    std::span<const uint8_t> encoded_without_term{};
    if (!cobs_encode(raw_scratch.first(raw_used), encoded_buffer.first(encoded_buffer.size() - 1u), &encoded_without_term)) {
        return false;
    }

    const size_t total_size = encoded_without_term.size() + 1u;
    encoded_buffer[encoded_without_term.size()] = 0u;
    *out_encoded = encoded_buffer.first(total_size);
    return true;
}

size_t encoded_control_frame_upper_bound(const size_t payload_size) {
    const size_t raw_size = kHeaderSize + payload_size + kCrcSize;
    return raw_size + (raw_size / 254u) + 2u + 1u;
}

bool decode_control_frame_view(
    const std::span<const uint8_t> encoded_frame,
    const std::span<uint8_t> raw_scratch,
    ControlFrameViewDecodeResult* const out_result
) {
    if (out_result == nullptr) {
        return false;
    }

    *out_result = ControlFrameViewDecodeResult{};
    std::span<const uint8_t> raw{};
    if (!cobs_decode(encoded_frame, raw_scratch, &raw)) {
        out_result->status = ControlTransportStatus::InvalidFrame;
        return true;
    }
    if (raw.size() < kMinimumRawFrameSize) {
        out_result->status = ControlTransportStatus::InvalidFrame;
        return true;
    }

    out_result->reply_ready = true;
    out_result->reply_sequence = raw[2];

    if (raw[0] != kControlProtocolVersion) {
        out_result->status = ControlTransportStatus::UnsupportedVersion;
        return true;
    }

    out_result->frame.kind = static_cast<ControlFrameKind>(raw[1]);
    if (out_result->frame.kind != ControlFrameKind::Request && out_result->frame.kind != ControlFrameKind::Response) {
        out_result->status = ControlTransportStatus::UnsupportedKind;
        return true;
    }

    if (!is_valid_transport_status(raw[3]) || !is_valid_response_code(raw[4])) {
        out_result->status = ControlTransportStatus::InvalidFrame;
        return true;
    }

    const uint16_t payload_size = read_u16_le(raw, 7u);
    const size_t expected_size = kHeaderSize + static_cast<size_t>(payload_size) + kCrcSize;
    if (expected_size != raw.size()) {
        out_result->status = ControlTransportStatus::BadLength;
        return true;
    }

    const uint32_t expected_crc = read_u32_le(raw, raw.size() - kCrcSize);
    const uint32_t actual_crc = crc32(raw.first(raw.size() - kCrcSize));
    if (expected_crc != actual_crc) {
        out_result->status = ControlTransportStatus::BadCrc;
        return true;
    }

    const auto transport_status = static_cast<ControlTransportStatus>(raw[3]);
    const auto response_code = static_cast<ControlResponseCode>(raw[4]);
    const uint16_t content_format = read_u16_le(raw, 5u);
    const bool has_content_format = content_format != kContentFormatAbsent;
    const bool request_metadata_ok =
        out_result->frame.kind != ControlFrameKind::Request ||
        (transport_status == ControlTransportStatus::Ok && response_code == ControlResponseCode::Ok);
    const bool response_metadata_ok =
        out_result->frame.kind != ControlFrameKind::Response ||
        transport_status == ControlTransportStatus::Ok ||
        (response_code == ControlResponseCode::Ok && !has_content_format && payload_size == 0u);
    if (!request_metadata_ok || !response_metadata_ok) {
        out_result->status = ControlTransportStatus::InvalidFrame;
        return true;
    }

    out_result->frame_ready = true;
    out_result->status = ControlTransportStatus::Ok;
    out_result->frame.sequence = raw[2];
    out_result->frame.transport_status = transport_status;
    out_result->frame.response_code = response_code;
    out_result->frame.has_content_format = has_content_format;
    out_result->frame.content_format = has_content_format ? content_format : 0u;
    out_result->frame.payload = raw.subspan(kHeaderSize, payload_size);
    return true;
}

ControlFrameStreamDecoder::ControlFrameStreamDecoder(const uint64_t inter_byte_timeout_ms, const size_t max_encoded_frame_bytes)
    : inter_byte_timeout_ms_(inter_byte_timeout_ms),
      max_encoded_frame_bytes_(std::min(max_encoded_frame_bytes, encoded_frame_.size())) {}

bool ControlFrameStreamDecoder::push_byte_view(
    const uint8_t byte,
    const uint64_t now_ms,
    ControlFrameViewDecodeResult* const out_result
) {
    if (out_result != nullptr) {
        *out_result = ControlFrameViewDecodeResult{};
    }

    discard_stale(now_ms);

    if (byte == 0u) {
        if (overflowed_ || encoded_frame_size_ == 0u) {
            reset();
            return false;
        }

        ControlFrameViewDecodeResult view_result{};
        (void)decode_control_frame_view(
            std::span<const uint8_t>(encoded_frame_.data(), encoded_frame_size_),
            std::span<uint8_t>(raw_frame_),
            &view_result
        );
        reset();

        if (out_result != nullptr) {
            *out_result = view_result;
        }
        return true;
    }

    if (overflowed_) {
        last_rx_ms_ = now_ms;
        return false;
    }

    if (encoded_frame_size_ >= max_encoded_frame_bytes_ || encoded_frame_size_ >= encoded_frame_.size()) {
        overflowed_ = true;
        encoded_frame_size_ = 0u;
        last_rx_ms_ = now_ms;
        return false;
    }

    encoded_frame_[encoded_frame_size_++] = byte;
    last_rx_ms_ = now_ms;
    return false;
}

void ControlFrameStreamDecoder::discard_stale(const uint64_t now_ms) {
    if ((encoded_frame_size_ == 0u && !overflowed_) || inter_byte_timeout_ms_ == 0u) {
        return;
    }
    if ((now_ms - last_rx_ms_) >= inter_byte_timeout_ms_) {
        reset();
    }
}

void ControlFrameStreamDecoder::reset() {
    encoded_frame_size_ = 0u;
    overflowed_ = false;
    last_rx_ms_ = 0u;
}

}  // namespace prf::serial
