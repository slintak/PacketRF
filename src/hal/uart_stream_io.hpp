#pragma once

#include <cstdint>

#include "serial/stream_io.hpp"

struct uart_inst;

namespace prf::hal {

/// Default board UART-backed byte stream used by local control transport.
class UartStreamIo final : public prf::serial::IStreamIo {
public:
    explicit UartStreamIo(uint32_t baud_rate = 115200u);

    bool init() override;
    void service() override;
    uint32_t available() override;
    uint32_t read(void* buffer, uint32_t length) override;
    uint32_t write(const void* buffer, uint32_t length, uint32_t timeout_ms) override;
    const char* label() const override { return "uart"; }

private:
    struct uart_inst* instance_ = nullptr;
    uint32_t baud_rate_ = 0u;
    bool initialized_ = false;
};

}  // namespace prf::hal
