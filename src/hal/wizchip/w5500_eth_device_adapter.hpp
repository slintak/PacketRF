#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "hal/gpio_irq.hpp"
#include "hal/wizchip/w5500_device.hpp"
#include "net/eth/netif.hpp"

namespace prf::hal::wizchip {

/**
 * \brief Ethernet-device adapter over W5500 MACRAW HAL backend.
 *
 * This adapter is owned by HAL because it depends on W5500 register layout and
 * the concrete W5500Device transport API.
 */
class W5500EthDeviceAdapter final : public net::eth::IEthernetDevice {
public:
    using HalConfig = W5500Device::Config;
    using HalRuntimeConfig = W5500Device::RuntimeConfig;

    explicit W5500EthDeviceAdapter(W5500Device& device);

    /// Stores hardware and runtime parameters that are used on first init.
    void configure(const HalConfig& hal_config, const HalRuntimeConfig& runtime_config);

    /// Initializes SPI/GPIO transport and W5500 MACRAW mode.
    bool init() override;
    /// Periodic service hook (currently no-op for W5500 path).
    void service() override;
    /// Returns true when adapter was initialized and W5500 responds.
    bool ready() const override;
    /// Reads PHYCFGR link bit from W5500 common register space.
    bool link_up() const override;
    /// Returns maximum Ethernet frame bytes without FCS (1514 by contract).
    size_t mtu_bytes() const override;
    /// Returns configured source MAC used by MACRAW runtime.
    const uint8_t* mac_address() const override;
    /// Attaches network task handle so IRQ can wake the runtime immediately.
    void set_rx_wakeup_context(TaskHandle_t task_handle) override;
    /// Sends one complete Ethernet frame through W5500 MACRAW TX path.
    bool enqueue_tx_frame(const uint8_t* frame, size_t frame_size) override;
    /// Receives one Ethernet frame from W5500 MACRAW RX path.
    bool dequeue_rx_frame(uint8_t* out, size_t out_capacity, size_t* out_size) override;

private:
    static void irq_gpio_callback(uint32_t gpio, uint32_t events, void* user_ctx);
    void on_irq_from_isr(uint32_t gpio, uint32_t events);
    void configure_irq_binding();

    static constexpr uint16_t kPhyConfigRegister = 0x002Eu;
    static constexpr uint8_t kPhyLinkUpMask = 0x01u;

    W5500Device& device_;
    prf::hal::GpioIrqBinding irq_binding_{};
    HalConfig hal_config_{};
    HalRuntimeConfig runtime_config_{};
    std::atomic_bool rx_irq_pending_{false};
    TaskHandle_t rx_wakeup_task_ = nullptr;
    bool configured_ = false;
    bool initialized_ = false;
};

}  // namespace prf::hal::wizchip
