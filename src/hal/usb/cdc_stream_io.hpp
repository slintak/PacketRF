#pragma once

#include <cstdint>

#include "hal/usb/cdc_io.hpp"
#include "serial/stream_io.hpp"

namespace prf::hal::usb {

/// TinyUSB CDC-backed byte stream used by serial control transport.
class CdcStreamIo final : public prf::serial::IStreamIo {
public:
    explicit CdcStreamIo(prf::usb::cdc::ICdcIo& cdc, uint8_t interface_id = 0u)
        : cdc_(cdc), interface_id_(interface_id) {}

    bool init() override;
    void service() override;
    uint32_t available() override;
    uint32_t read(void* buffer, uint32_t length) override;
    uint32_t write(const void* buffer, uint32_t length, uint32_t timeout_ms) override;
    const char* label() const override { return "usb-cdc"; }

private:
    prf::usb::cdc::ICdcIo& cdc_;
    uint8_t interface_id_ = 0u;
};

}  // namespace prf::hal::usb
