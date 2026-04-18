#include "pr/afsk/bit_buffer.hpp"

namespace prf::pr::afsk {

namespace {

constexpr std::uint8_t bit_mask(const std::size_t index_bits) {
    return static_cast<std::uint8_t>(1U << (index_bits & 0x7U));
}

constexpr std::size_t byte_index(const std::size_t index_bits) {
    return index_bits >> 3U;
}

}  // namespace

void BitBuffer::clear() {
    data_.fill(0U);
    read_index_bits_ = 0U;
    write_index_bits_ = 0U;
    count_bits_ = 0U;
}

bool BitBuffer::push(const bool bit) {
    if (count_bits_ >= kCapacityBits) {
        return false;
    }

    const std::size_t byte = byte_index(write_index_bits_);
    const std::uint8_t mask = bit_mask(write_index_bits_);
    if (bit) {
        data_[byte] = static_cast<std::uint8_t>(data_[byte] | mask);
    } else {
        data_[byte] = static_cast<std::uint8_t>(data_[byte] & ~mask);
    }

    write_index_bits_ = (write_index_bits_ + 1U) & kMask;
    ++count_bits_;
    return true;
}

bool BitBuffer::pop(bool* out_bit) {
    if (out_bit == nullptr || count_bits_ == 0U) {
        return false;
    }

    const std::size_t byte = byte_index(read_index_bits_);
    const std::uint8_t mask = bit_mask(read_index_bits_);
    *out_bit = (data_[byte] & mask) != 0U;

    read_index_bits_ = (read_index_bits_ + 1U) & kMask;
    --count_bits_;
    return true;
}

std::size_t BitBuffer::size() const {
    return count_bits_;
}

}  // namespace prf::pr::afsk
