#pragma once

#include <cstddef>
#include <cstdint>

namespace prf::usb::cdc {

class ICdcIo {
public:
    virtual ~ICdcIo() = default;
    virtual bool init() = 0;
    virtual void service() = 0;
    virtual bool connected(uint8_t interface_id) = 0;
    virtual uint8_t line_state(uint8_t interface_id) = 0;
    virtual uint32_t available(uint8_t interface_id) = 0;
    virtual uint32_t read(uint8_t interface_id, void* buffer, uint32_t length) = 0;
    virtual uint32_t write(uint8_t interface_id, const void* buffer, uint32_t length, uint32_t timeout_ms) = 0;
};

bool init();
void service();

bool connected(uint8_t interface_id);
uint8_t line_state(uint8_t interface_id);
uint32_t available(uint8_t interface_id);
uint32_t read(uint8_t interface_id, void* buffer, uint32_t length);
uint32_t write(uint8_t interface_id, const void* buffer, uint32_t length, uint32_t timeout_ms);

class TinyUsbCdcIo final : public ICdcIo {
public:
    bool init() override { return cdc::init(); }
    void service() override { cdc::service(); }
    bool connected(const uint8_t interface_id) override { return cdc::connected(interface_id); }
    uint8_t line_state(const uint8_t interface_id) override { return cdc::line_state(interface_id); }
    uint32_t available(const uint8_t interface_id) override { return cdc::available(interface_id); }
    uint32_t read(const uint8_t interface_id, void* buffer, const uint32_t length) override { return cdc::read(interface_id, buffer, length); }
    uint32_t write(const uint8_t interface_id, const void* buffer, const uint32_t length, const uint32_t timeout_ms) override {
        return cdc::write(interface_id, buffer, length, timeout_ms);
    }
};

inline ICdcIo& default_io() {
    static TinyUsbCdcIo backend;
    return backend;
}

}  // namespace prf::usb::cdc
