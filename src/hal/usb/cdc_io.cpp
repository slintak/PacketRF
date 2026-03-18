#include "hal/usb/cdc_io.hpp"

#include <algorithm>

#include "FreeRTOS.h"
#include "pico/time.h"
#include "semphr.h"
#include "tusb.h"

namespace prf::usb::cdc {
namespace {

SemaphoreHandle_t g_usb_mutex = nullptr;
constexpr uint32_t kUsbIoShortLockMs = 2;

bool lock(const uint32_t timeout_ms) {
    if (g_usb_mutex == nullptr) {
        return false;
    }
    return xSemaphoreTake(g_usb_mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void unlock() {
    if (g_usb_mutex != nullptr) {
        (void)xSemaphoreGive(g_usb_mutex);
    }
}

}  // namespace

bool init() {
    if (g_usb_mutex != nullptr) {
        return true;
    }
    g_usb_mutex = xSemaphoreCreateMutex();
    return g_usb_mutex != nullptr;
}

void service() {
    if (!lock(0)) {
        return;
    }
    tud_task();
    unlock();
}

bool connected(const uint8_t interface_id) {
    if (!lock(kUsbIoShortLockMs)) {
        return false;
    }
    tud_task();
    const bool is_connected = tud_cdc_n_connected(interface_id);
    unlock();
    return is_connected;
}

uint8_t line_state(const uint8_t interface_id) {
    if (!lock(kUsbIoShortLockMs)) {
        return 0;
    }
    tud_task();
    const uint8_t state = tud_cdc_n_get_line_state(interface_id);
    unlock();
    return state;
}

uint32_t available(const uint8_t interface_id) {
    if (!lock(kUsbIoShortLockMs)) {
        return 0;
    }
    tud_task();
    const uint32_t size = tud_cdc_n_available(interface_id);
    unlock();
    return size;
}

uint32_t read(const uint8_t interface_id, void* buffer, const uint32_t length) {
    if (!lock(kUsbIoShortLockMs)) {
        return 0;
    }
    tud_task();
    const uint32_t received = tud_cdc_n_read(interface_id, buffer, length);
    unlock();
    return received;
}

uint32_t write(const uint8_t interface_id, const void* buffer, const uint32_t length, const uint32_t timeout_ms) {
    const auto* bytes = static_cast<const uint8_t*>(buffer);
    uint32_t sent = 0;
    const absolute_time_t deadline = make_timeout_time_ms(timeout_ms);

    while (sent < length) {
        if (!lock(kUsbIoShortLockMs)) {
            if (time_reached(deadline)) {
                break;
            }
            sleep_us(100);
            continue;
        }

        tud_task();
        const uint32_t writable = tud_cdc_n_write_available(interface_id);
        uint32_t written = 0u;
        if (writable > 0u) {
            const uint32_t chunk = std::min<uint32_t>(writable, length - sent);
            written = tud_cdc_n_write(interface_id, bytes + sent, chunk);
            if (written > 0u) {
                (void)tud_cdc_n_write_flush(interface_id);
            }
        }
        unlock();

        if (written == 0u) {
            if (time_reached(deadline)) {
                break;
            }
            sleep_us(100);
            continue;
        }

        sent += written;
    }
    return sent;
}

}  // namespace prf::usb::cdc
