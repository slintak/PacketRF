#include "hal/random.hpp"

#include <cstring>

#include "pico/rand.h"

namespace prf::hal {

#if defined(PICO_RP2350) && (PICO_RP2350 == 1)
#if !defined(PICO_RAND_ENTROPY_SRC_TRNG) || (PICO_RAND_ENTROPY_SRC_TRNG != 1)
#error "RP2350 crypto key generation requires PICO_RAND_ENTROPY_SRC_TRNG=1"
#endif
#if !defined(PICO_RAND_SEED_ENTROPY_SRC_TRNG) || (PICO_RAND_SEED_ENTROPY_SRC_TRNG != 1)
#error "RP2350 crypto key generation requires PICO_RAND_SEED_ENTROPY_SRC_TRNG=1"
#endif
#endif

bool fill_random_bytes(uint8_t* const out, const size_t size) {
    if (out == nullptr) {
        return false;
    }

    size_t offset = 0u;
    while (offset < size) {
        const uint64_t chunk = get_rand_64();
        const size_t remaining = size - offset;
        const size_t copy_size = (remaining < sizeof(chunk)) ? remaining : sizeof(chunk);
        std::memcpy(out + offset, &chunk, copy_size);
        offset += copy_size;
    }
    return true;
}

}  // namespace prf::hal
