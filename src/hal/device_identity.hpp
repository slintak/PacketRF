#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace prf::hal::device {

bool read_unique_id_8(std::array<uint8_t, 8>* out_id);
bool read_serial_number(std::array<char, 17>* out_serial_number);

}  // namespace prf::hal::device
