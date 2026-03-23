#include "crypto/device_random_source.hpp"

#include "hal/random.hpp"

namespace prf::crypto {

bool DeviceRandomSource::fill(uint8_t* const out, const size_t size) {
    return prf::hal::fill_random_bytes(out, size);
}

}  // namespace prf::crypto
