#include "hal/wizchip/w5500_eth_device_adapter.hpp"

#include "FreeRTOS.h"
#include "logger/logger.hpp"
#include "task.h"

namespace prf::hal::wizchip {

W5500EthDeviceAdapter::W5500EthDeviceAdapter(W5500Device& device) : device_(device) {}

void W5500EthDeviceAdapter::configure(const HalConfig& hal_config, const HalRuntimeConfig& runtime_config) {
    hal_config_ = hal_config;
    runtime_config_ = runtime_config;
    configured_ = true;
    initialized_ = false;
    irq_binding_.disable();
    rx_irq_pending_.store(false, std::memory_order_release);
}

bool W5500EthDeviceAdapter::init() {
    if (!configured_) {
        return false;
    }
    if (initialized_) {
        return true;
    }
    if (!device_.init(hal_config_)) {
        return false;
    }
    if (!device_.initialize_macraw(runtime_config_)) {
        return false;
    }
    initialized_ = true;
    configure_irq_binding();
    rx_irq_pending_.store(device_.macraw_interrupt_pending(), std::memory_order_release);
    return true;
}

bool W5500EthDeviceAdapter::ready() const {
    return initialized_ && device_.ready();
}

void W5500EthDeviceAdapter::service() {
    if (!ready()) {
        return;
    }
    if (device_.macraw_interrupt_pending()) {
        rx_irq_pending_.store(true, std::memory_order_release);
    }
}

bool W5500EthDeviceAdapter::link_up() const {
    if (!ready()) {
        return false;
    }
    uint8_t phy_cfg = 0u;
    if (!device_.read_common_u8(kPhyConfigRegister, &phy_cfg)) {
        return false;
    }
    return (phy_cfg & kPhyLinkUpMask) != 0u;
}

size_t W5500EthDeviceAdapter::mtu_bytes() const {
    return prf::net::eth::kDefaultFrameBytesNoFcs;
}

const uint8_t* W5500EthDeviceAdapter::mac_address() const {
    return runtime_config_.mac_address.data();
}

void W5500EthDeviceAdapter::set_rx_wakeup_context(const TaskHandle_t task_handle) {
    rx_wakeup_task_ = task_handle;
    configure_irq_binding();
}

bool W5500EthDeviceAdapter::enqueue_tx_frame(const uint8_t* const frame, const size_t frame_size) {
    return ready() && device_.macraw_send_frame(frame, frame_size);
}

bool W5500EthDeviceAdapter::dequeue_rx_frame(uint8_t* const out, const size_t out_capacity, size_t* const out_size) {
    if (!ready()) {
        return false;
    }
    if (!rx_irq_pending_.load(std::memory_order_acquire) && !device_.macraw_interrupt_pending()) {
        return false;
    }
    const bool ok = device_.macraw_receive_frame(out, out_capacity, out_size, 0u);
    rx_irq_pending_.store(device_.macraw_interrupt_pending(), std::memory_order_release);
    return ok;
}

void W5500EthDeviceAdapter::irq_gpio_callback(const uint32_t gpio, const uint32_t events, void* const user_ctx) {
    auto* const self = static_cast<W5500EthDeviceAdapter*>(user_ctx);
    if (self == nullptr) {
        return;
    }
    self->on_irq_from_isr(gpio, events);
}

void W5500EthDeviceAdapter::on_irq_from_isr(const uint32_t gpio, const uint32_t events) {
    if (!irq_binding_.enabled() || gpio != irq_binding_.pin_number() ||
        (events & static_cast<uint32_t>(prf::hal::GpioIrqBinding::Event::EdgeFall)) == 0u) {
        return;
    }
    rx_irq_pending_.store(true, std::memory_order_release);
    if (rx_wakeup_task_ == nullptr) {
        return;
    }
    BaseType_t higher_prio_task_woken = pdFALSE;
    vTaskNotifyGiveFromISR(rx_wakeup_task_, &higher_prio_task_woken);
    portYIELD_FROM_ISR(higher_prio_task_woken);
}

void W5500EthDeviceAdapter::configure_irq_binding() {
    if (!initialized_ || rx_wakeup_task_ == nullptr || irq_binding_.enabled()) {
        return;
    }
    if (!device_.enable_interrupt_irq(irq_binding_, &W5500EthDeviceAdapter::irq_gpio_callback, this)) {
        PRF_LOG_WARNING("w5500: failed to arm INT GPIO IRQ, falling back to task-time polling");
    }
}

}  // namespace prf::hal::wizchip
