#include "hal/device_identity.hpp"

#include <cstddef>

#include "pico/unique_id.h"

namespace prf::hal::device {

bool read_unique_id_8(std::array<uint8_t, 8>* const out_id) {
    if (out_id == nullptr) {
        return false;
    }
    pico_unique_board_id_t board_id{};
    pico_get_unique_board_id(&board_id);
    for (size_t i = 0; i < out_id->size(); ++i) {
        (*out_id)[i] = board_id.id[i];
    }
    return true;
}

bool read_serial_number(std::array<char, 17>* const out_serial_number) {
    if (out_serial_number == nullptr) {
        return false;
    }

    std::array<uint8_t, 8> unique_id{};
    if (!read_unique_id_8(&unique_id)) {
        return false;
    }

    constexpr char kHex[] = "0123456789abcdef";
    for (size_t i = 0; i < unique_id.size(); ++i) {
        (*out_serial_number)[i * 2u] = kHex[(unique_id[i] >> 4u) & 0x0Fu];
        (*out_serial_number)[i * 2u + 1u] = kHex[unique_id[i] & 0x0Fu];
    }
    (*out_serial_number)[16] = '\0';
    return true;
}

}  // namespace prf::hal::device
