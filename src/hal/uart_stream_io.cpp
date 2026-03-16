#include "hal/uart_stream_io.hpp"

#include <algorithm>

#include "pico/time.h"

extern "C" {
#include "hardware/gpio.h"
#include "hardware/uart.h"
}

namespace prf::hal {
namespace {

#if !defined(PICO_DEFAULT_UART)
#error "PICO_DEFAULT_UART must be defined by the board header"
#endif

#if !defined(PICO_DEFAULT_UART_TX_PIN) || !defined(PICO_DEFAULT_UART_RX_PIN)
#error "PICO_DEFAULT_UART_TX_PIN and PICO_DEFAULT_UART_RX_PIN must be defined by the board header"
#endif

#if PICO_DEFAULT_UART == 0
uart_inst_t* default_uart_instance() {
    return uart0;
}
#elif PICO_DEFAULT_UART == 1
uart_inst_t* default_uart_instance() {
    return uart1;
}
#else
#error "Unsupported PICO_DEFAULT_UART value"
#endif

}  // namespace

UartStreamIo::UartStreamIo(const uint32_t baud_rate)
    : instance_(default_uart_instance()),
      baud_rate_(baud_rate) {}

bool UartStreamIo::init() {
    if (initialized_) {
        return true;
    }

    if (instance_ == nullptr) {
        return false;
    }

    (void)uart_init(instance_, baud_rate_);
    gpio_set_function(PICO_DEFAULT_UART_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(PICO_DEFAULT_UART_RX_PIN, GPIO_FUNC_UART);
    uart_set_hw_flow(instance_, false, false);
    uart_set_format(instance_, 8u, 1u, UART_PARITY_NONE);
    uart_set_fifo_enabled(instance_, true);
    uart_set_translate_crlf(instance_, false);
    initialized_ = true;
    return true;
}

void UartStreamIo::service() {}

uint32_t UartStreamIo::available() {
    if (!initialized_) {
        return 0u;
    }
    return uart_is_readable(instance_) ? 1u : 0u;
}

uint32_t UartStreamIo::read(void* const buffer, const uint32_t length) {
    if (!initialized_ || buffer == nullptr || length == 0u) {
        return 0u;
    }

    auto* const out = static_cast<uint8_t*>(buffer);
    uint32_t received = 0u;
    while (received < length && uart_is_readable(instance_)) {
        out[received++] = static_cast<uint8_t>(uart_getc(instance_));
    }
    return received;
}

uint32_t UartStreamIo::write(const void* const buffer, const uint32_t length, const uint32_t timeout_ms) {
    if (!initialized_ || buffer == nullptr || length == 0u) {
        return 0u;
    }

    const auto* const bytes = static_cast<const uint8_t*>(buffer);
    uint32_t written = 0u;
    const absolute_time_t deadline = make_timeout_time_ms(timeout_ms);
    while (written < length) {
        if (!uart_is_writable(instance_)) {
            if (time_reached(deadline)) {
                break;
            }
            sleep_us(100);
            continue;
        }

        const uint32_t chunk = std::min<uint32_t>(length - written, 16u);
        for (uint32_t i = 0u; i < chunk; ++i) {
            uart_putc_raw(instance_, bytes[written++]);
        }
    }

    return written;
}

}  // namespace prf::hal
