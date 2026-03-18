#include "hal/usb/cdc_stream_io.hpp"

namespace prf::hal::usb {

bool CdcStreamIo::init() {
    return cdc_.init();
}

void CdcStreamIo::service() {
    cdc_.service();
}

uint32_t CdcStreamIo::available() {
    return cdc_.available(interface_id_);
}

uint32_t CdcStreamIo::read(void* const buffer, const uint32_t length) {
    return cdc_.read(interface_id_, buffer, length);
}

uint32_t CdcStreamIo::write(const void* const buffer, const uint32_t length, const uint32_t timeout_ms) {
    return cdc_.write(interface_id_, buffer, length, timeout_ms);
}

}  // namespace prf::hal::usb
