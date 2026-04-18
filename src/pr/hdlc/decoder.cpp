#include "pr/hdlc/decoder.hpp"

namespace prf::pr::hdlc {

void HdlcDecoder::reset() {
    have_prev_level_ = true;
    prev_level_ = true;
    in_frame_ = false;
    hunt_shift_ = 0U;
    hunt_bits_ = 0U;
    ones_count_ = 0U;
    frame_byte_count_ = 0U;
    current_byte_ = 0U;
    current_bit_index_ = 0U;
    byte_read_ = 0U;
    byte_write_ = 0U;
    byte_count_ = 0U;
    event_read_ = 0U;
    event_write_ = 0U;
    event_count_ = 0U;
    current_frame_ = {};
    frame_read_ = 0U;
    frame_write_ = 0U;
    frame_count_ = 0U;
}

void HdlcDecoder::process_level_bit(const bool level_bit) {
    if (!have_prev_level_) {
        prev_level_ = level_bit;
        have_prev_level_ = true;
        return;
    }

    const bool bit = (level_bit == prev_level_);
    prev_level_ = level_bit;

    if (!in_frame_) {
        hunt_shift_ = static_cast<std::uint8_t>((hunt_shift_ >> 1U) | (bit ? 0x80U : 0x00U));
        if (hunt_bits_ < 8U) {
            ++hunt_bits_;
        }
        if (hunt_bits_ >= 8U && hunt_shift_ == kFlagByte) {
            start_frame();
        }
        return;
    }

    if (bit) {
        ++ones_count_;
        if (ones_count_ <= 5U) {
            append_data_bit(true);
            return;
        }
        if (ones_count_ == 6U) {
            return;
        }
        abort_frame();
        return;
    }

    if (ones_count_ == 5U) {
        ones_count_ = 0U;
        return;
    }
    if (ones_count_ == 6U) {
        end_frame();
        return;
    }

    ones_count_ = 0U;
    append_data_bit(false);
}

bool HdlcDecoder::pop_byte(std::uint8_t* out_byte) {
    if (out_byte == nullptr || byte_count_ == 0U) {
        return false;
    }
    *out_byte = byte_queue_[byte_read_];
    byte_read_ = (byte_read_ + 1U) % kByteQueueCapacity;
    --byte_count_;
    return true;
}

bool HdlcDecoder::pop_event(FrameEvent* out_event) {
    if (out_event == nullptr || event_count_ == 0U) {
        return false;
    }
    *out_event = event_queue_[event_read_];
    event_read_ = (event_read_ + 1U) % kEventQueueCapacity;
    --event_count_;
    return true;
}

bool HdlcDecoder::pop_frame(DecodedFrame* out_frame) {
    if (out_frame == nullptr || frame_count_ == 0U) {
        return false;
    }
    *out_frame = frame_queue_[frame_read_];
    frame_read_ = (frame_read_ + 1U) % kFrameQueueCapacity;
    --frame_count_;
    return true;
}

void HdlcDecoder::start_frame() {
    in_frame_ = true;
    ones_count_ = 0U;
    current_byte_ = 0U;
    current_bit_index_ = 0U;
    frame_byte_count_ = 0U;
    current_frame_ = {};
    hunt_shift_ = 0U;
    hunt_bits_ = 0U;
    (void)push_event(FrameEvent::kFrameStarted);
}

void HdlcDecoder::end_frame() {
    in_frame_ = false;
    ones_count_ = 0U;
    current_byte_ = 0U;
    current_bit_index_ = 0U;
    hunt_shift_ = kFlagByte;
    hunt_bits_ = 8U;
    if (frame_byte_count_ > 0U) {
        current_frame_.length = frame_byte_count_;
        (void)push_frame(current_frame_);
        (void)push_event(FrameEvent::kFrameEnded);
    }
    frame_byte_count_ = 0U;
}

void HdlcDecoder::abort_frame() {
    in_frame_ = false;
    ones_count_ = 0U;
    current_byte_ = 0U;
    current_bit_index_ = 0U;
    frame_byte_count_ = 0U;
    hunt_shift_ = 0U;
    hunt_bits_ = 0U;
    (void)push_event(FrameEvent::kFrameAborted);
}

void HdlcDecoder::append_data_bit(const bool bit) {
    if (bit) {
        current_byte_ = static_cast<std::uint8_t>(current_byte_ | (1U << current_bit_index_));
    }

    ++current_bit_index_;
    if (current_bit_index_ >= 8U) {
        if (frame_byte_count_ >= current_frame_.bytes.size()) {
            abort_frame();
            return;
        }
        current_frame_.bytes[frame_byte_count_] = current_byte_;
        (void)push_byte(current_byte_);
        ++frame_byte_count_;
        current_byte_ = 0U;
        current_bit_index_ = 0U;
    }
}

bool HdlcDecoder::push_byte(const std::uint8_t value) {
    if (byte_count_ >= kByteQueueCapacity) {
        return false;
    }
    byte_queue_[byte_write_] = value;
    byte_write_ = (byte_write_ + 1U) % kByteQueueCapacity;
    ++byte_count_;
    return true;
}

bool HdlcDecoder::push_event(const FrameEvent event) {
    if (event_count_ >= kEventQueueCapacity) {
        return false;
    }
    event_queue_[event_write_] = event;
    event_write_ = (event_write_ + 1U) % kEventQueueCapacity;
    ++event_count_;
    return true;
}

bool HdlcDecoder::push_frame(const DecodedFrame& frame) {
    if (frame_count_ >= kFrameQueueCapacity) {
        return false;
    }
    frame_queue_[frame_write_] = frame;
    frame_write_ = (frame_write_ + 1U) % kFrameQueueCapacity;
    ++frame_count_;
    return true;
}

}  // namespace prf::pr::hdlc
