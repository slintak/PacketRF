#include "pr/ax25/frame_decoder.hpp"

#include <span>

#include "pr/ax25/fcs.hpp"

namespace prf::pr::ax25 {

void FrameDecoder::reset() {
    hdlc_.reset();
    output_read_ = 0U;
    output_write_ = 0U;
    output_count_ = 0U;
    stats_ = {};
}

void FrameDecoder::process_level_bit(const bool level_bit) {
    hdlc_.process_level_bit(level_bit);
    drain_hdlc_frames();
}

bool FrameDecoder::pop_frame(RawFrame* out_frame) {
    if (out_frame == nullptr || output_count_ == 0U) {
        return false;
    }
    *out_frame = output_queue_[output_read_];
    output_read_ = (output_read_ + 1U) % kOutputQueueCapacity;
    --output_count_;
    return true;
}

FrameDecoderStats FrameDecoder::stats() const {
    return stats_;
}

bool FrameDecoder::push_frame(const RawFrame& frame) {
    if (output_count_ >= kOutputQueueCapacity) {
        ++stats_.output_overflow;
        return false;
    }
    output_queue_[output_write_] = frame;
    output_write_ = (output_write_ + 1U) % kOutputQueueCapacity;
    ++output_count_;
    return true;
}

void FrameDecoder::drain_hdlc_frames() {
    prf::pr::hdlc::DecodedFrame frame{};
    while (hdlc_.pop_frame(&frame)) {
        ++stats_.frames_seen;
        if (frame.length < 3U) {
            ++stats_.frames_too_short;
            continue;
        }
        if (frame.length > prf::pr::kMaxFrameBytesWithFcs) {
            ++stats_.frames_too_long;
            continue;
        }

        const auto span = std::span<const std::uint8_t>(frame.bytes.data(), frame.length);
        if (!validate_fcs(span)) {
            ++stats_.frames_invalid_fcs;
            continue;
        }

        RawFrame out{};
        out.length = frame.length - 2U;
        if (out.length > out.bytes.size()) {
            ++stats_.frames_too_long;
            continue;
        }
        for (std::size_t i = 0U; i < out.length; ++i) {
            out.bytes[i] = frame.bytes[i];
        }

        if (push_frame(out)) {
            ++stats_.frames_valid;
        }
    }
}

}  // namespace prf::pr::ax25
