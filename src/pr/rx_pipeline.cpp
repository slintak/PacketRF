#include "pr/rx_pipeline.hpp"

namespace prf::pr {

void RxPipeline::reset() {
    afsk_.reset();
    frames_.reset();
    ui_read_ = 0U;
    ui_write_ = 0U;
    ui_count_ = 0U;
    ui_frames_valid_ = 0U;
    ui_frames_invalid_ = 0U;
    ui_frames_ipv4_ = 0U;
    output_overflow_ = 0U;
}

bool RxPipeline::set_sample_rate(const std::uint32_t sample_rate_hz) {
    return afsk_.set_sample_rate(sample_rate_hz);
}

bool RxPipeline::set_mode(const PacketRadioMode mode) {
    return afsk_.set_mode(mode);
}

void RxPipeline::process_level_bit(const bool level_bit) {
    frames_.process_level_bit(level_bit);
    drain_raw_frames();
}

void RxPipeline::process_sample(const std::int16_t sample) {
    afsk_.process_sample(sample);
    drain_levels();
    drain_raw_frames();
}

void RxPipeline::process_block(const std::span<const std::int16_t> samples) {
    for (const std::int16_t sample : samples) {
        process_sample(sample);
    }
}

bool RxPipeline::pop_ui_frame(ax25::ParsedUiFrame* const out_frame) {
    if (out_frame == nullptr || ui_count_ == 0U) {
        return false;
    }
    *out_frame = ui_queue_[ui_read_];
    ui_read_ = (ui_read_ + 1U) % kUiQueueCapacity;
    --ui_count_;
    return true;
}

RxPipelineStats RxPipeline::stats() const {
    RxPipelineStats out{};
    out.afsk = afsk_.quality_stats();
    out.frame_decoder = frames_.stats();
    out.ui_frames_valid = ui_frames_valid_;
    out.ui_frames_invalid = ui_frames_invalid_;
    out.ui_frames_ipv4 = ui_frames_ipv4_;
    out.output_overflow = output_overflow_;
    return out;
}

void RxPipeline::drain_levels() {
    bool bit = false;
    while (afsk_.pop_bit(&bit)) {
        frames_.process_level_bit(bit);
    }
}

void RxPipeline::drain_raw_frames() {
    ax25::RawFrame raw{};
    while (frames_.pop_frame(&raw)) {
        ax25::ParsedUiFrame parsed{};
        ax25::ParseError error = ax25::ParseError::kNone;
        const auto span = std::span<const std::uint8_t>(raw.bytes.data(), raw.length);
        if (!ax25::parse_ui_frame(span, &parsed, &error)) {
            (void)error;
            ++ui_frames_invalid_;
            continue;
        }
        if (ax25::pid_is_ipv4(parsed.pid)) {
            ++ui_frames_ipv4_;
        }
        if (push_ui_frame(parsed)) {
            ++ui_frames_valid_;
        } else {
            ++output_overflow_;
        }
    }
}

bool RxPipeline::push_ui_frame(const ax25::ParsedUiFrame& frame) {
    if (ui_count_ >= kUiQueueCapacity) {
        return false;
    }
    ui_queue_[ui_write_] = frame;
    ui_write_ = (ui_write_ + 1U) % kUiQueueCapacity;
    ++ui_count_;
    return true;
}

}  // namespace prf::pr
