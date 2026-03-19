#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "hal/gpio_irq.hpp"
#include "hal/gpio_pin.hpp"
#include "hal/spi_bus.hpp"

namespace prf::hal::wizchip {

/**
 * \brief Low-level W5500 HAL driver for SPI-connected Ethernet MAC/PHY chip.
 *
 * This class owns only hardware-facing behavior:
 * - SPI register and buffer transactions
 * - GPIO-based reset and interrupt line handling
 * - optional DMA-backed payload transfer over SPI
 * - chip/runtime setup for Socket 0 in MACRAW mode
 *
 * It deliberately does not implement TCP/IP stack behavior, socket API policy,
 * or lwIP netif adaptation. Higher layers should use this class through
 * dependency injection and keep network policy outside HAL.
 */
class W5500Device final {
public:
    /**
     * \brief Static wiring and transport configuration for one W5500 instance.
     */
    struct Config final {
        /// SPI abstraction owned by the caller and injected into the driver.
        SpiBus* spi_bus = nullptr;
        /// MCU SPI controller instance, e.g. SpiBus::controller0()/controller1().
        void* spi_controller = nullptr;
        /// SPI bit rate used when initializing the injected SPI bus.
        uint32_t spi_baudrate_hz = 10'000'000u;
        /// GPIO pin mapping for SPI clock.
        uint32_t sck_pin = GpioPin::kInvalidPin;
        /// GPIO pin mapping for SPI MOSI.
        uint32_t mosi_pin = GpioPin::kInvalidPin;
        /// GPIO pin mapping for SPI MISO.
        uint32_t miso_pin = GpioPin::kInvalidPin;
        /// GPIO pin mapping for W5500 chip select (active low).
        uint32_t cs_pin = GpioPin::kInvalidPin;
        /// GPIO pin mapping for W5500 interrupt line (active low).
        uint32_t int_pin = GpioPin::kInvalidPin;
        /// GPIO pin mapping for W5500 reset line.
        uint32_t rst_pin = GpioPin::kInvalidPin;
        /// Enables DMA for SPI payload reads/writes when channels are available.
        bool use_dma = true;
    };

    /**
     * \brief Runtime chip configuration applied by \ref initialize_macraw().
     */
    struct RuntimeConfig final {
        /// Source MAC address written to SHAR register.
        std::array<uint8_t, 6> mac_address{0x02u, 0x00u, 0x00u, 0x00u, 0x00u, 0x01u};
        /// Retry timeout (RTR) in units of 100 microseconds.
        uint16_t retry_time_100us = 2000u;
        /// Retry count (RCR).
        uint8_t retry_count = 8u;
        /// Socket0 TX buffer size in KiB (allowed: 0/1/2/4/8/16).
        uint8_t socket0_tx_kib = 16u;
        /// Socket0 RX buffer size in KiB (allowed: 0/1/2/4/8/16).
        uint8_t socket0_rx_kib = 16u;
    };

    W5500Device() = default;
    ~W5500Device();

    /**
     * \brief Initializes bus/pins and optionally reserves DMA channels.
     * \param config Hardware and SPI transport configuration.
     * \return true on success, false on invalid configuration or init failure.
     */
    bool init(const Config& config);
    /**
     * \brief Reports if low-level transport and pins are initialized.
     */
    bool ready() const;

    /**
     * \brief Performs hardware reset pulse on W5500 reset pin.
     */
    bool hard_reset();
    /**
     * \brief Returns true when INT pin is active (low).
     */
    bool interrupt_pending() const;
    /**
     * \brief Binds falling-edge GPIO IRQ callback to the W5500 INT pin.
     */
    bool enable_interrupt_irq(prf::hal::GpioIrqBinding& binding, prf::hal::GpioIrqBinding::Callback callback, void* user_ctx) const;

    /**
     * \brief Initializes W5500 in MACRAW mode with default RuntimeConfig.
     */
    bool initialize_macraw();
    /**
     * \brief Initializes W5500 for MACRAW operation on Socket 0.
     *
     * This applies chip-level configuration (register defaults, SHAR, retry
     * parameters, socket buffer layout) and opens Socket 0 in MACRAW mode.
     */
    bool initialize_macraw(const RuntimeConfig& config);

    /**
     * \brief Reads raw bytes from selected W5500 block/address over SPI.
     */
    bool read(uint8_t block_select, uint16_t address, uint8_t* out, size_t len);
    /**
     * \brief Writes raw bytes to selected W5500 block/address over SPI.
     */
    bool write(uint8_t block_select, uint16_t address, const uint8_t* data, size_t len);

    /**
     * \brief Reads one byte from block/address.
     */
    bool read_u8(uint8_t block_select, uint16_t address, uint8_t* out);
    /**
     * \brief Writes one byte to block/address.
     */
    bool write_u8(uint8_t block_select, uint16_t address, uint8_t value);
    /**
     * \brief Reads one 16-bit big-endian register from block/address.
     */
    bool read_u16(uint8_t block_select, uint16_t address, uint16_t* out);
    /**
     * \brief Writes one 16-bit big-endian register to block/address.
     */
    bool write_u16(uint8_t block_select, uint16_t address, uint16_t value);

    /**
     * \brief Reads 8-bit register from common register block.
     */
    bool read_common_u8(uint16_t address, uint8_t* out);
    /**
     * \brief Writes 8-bit register to common register block.
     */
    bool write_common_u8(uint16_t address, uint8_t value);
    /**
     * \brief Reads 16-bit register from common register block.
     */
    bool read_common_u16(uint16_t address, uint16_t* out);
    /**
     * \brief Writes 16-bit register to common register block.
     */
    bool write_common_u16(uint16_t address, uint16_t value);
    /**
     * \brief Reads W5500 VERSIONR register.
     */
    bool read_version(uint8_t* out_version);

    /**
     * \brief Sends one Ethernet frame via MACRAW Socket 0.
     *
     * Frame data must include destination/source MAC and EtherType/payload.
     */
    bool macraw_send_frame(const uint8_t* frame, size_t frame_len, uint32_t timeout_ms = 20u);
    /**
     * \brief Receives one Ethernet frame from MACRAW Socket 0.
     *
     * Reads W5500 MACRAW length prefix and frame payload, advances RX pointer
     * and issues RECV command.
     */
    bool macraw_receive_frame(uint8_t* out_frame, size_t out_capacity, size_t* out_len, uint32_t timeout_ms = 1u);
    /**
     * \brief Issues RECV command for Socket 0.
     */
    bool macraw_ack_receive();
    /**
     * \brief Convenience alias for \ref interrupt_pending() in MACRAW context.
     */
    bool macraw_interrupt_pending() const;

private:
    static constexpr uint8_t kControlWriteMask = 0x04u;
    static constexpr uint8_t kControlOmVdm = 0x00u;
    static constexpr uint8_t kCommonRegisterBlock = 0x00u;
    static constexpr uint8_t kSocket0RegisterBlock = 0x01u;
    static constexpr uint8_t kSocket0TxBufferBlock = 0x02u;
    static constexpr uint8_t kSocket0RxBufferBlock = 0x03u;

    static constexpr uint16_t kVersionRegister = 0x0039u;
    static constexpr uint16_t kModeRegister = 0x0000u;
    static constexpr uint16_t kSourceHardwareAddressRegister = 0x0009u;
    static constexpr uint16_t kRetryTimeRegister = 0x0019u;
    static constexpr uint16_t kRetryCountRegister = 0x001Bu;
    static constexpr uint16_t kInterruptRegister = 0x0015u;
    static constexpr uint16_t kSocketInterruptMaskCommonRegister = 0x0018u;

    static constexpr uint16_t kSocketModeRegister = 0x0000u;
    static constexpr uint16_t kSocketCommandRegister = 0x0001u;
    static constexpr uint16_t kSocketInterruptRegister = 0x0002u;
    static constexpr uint16_t kSocketStatusRegister = 0x0003u;
    static constexpr uint16_t kSocketTxFreeSizeRegister = 0x0020u;
    static constexpr uint16_t kSocketTxWritePointerRegister = 0x0024u;
    static constexpr uint16_t kSocketRxReceivedSizeRegister = 0x0026u;
    static constexpr uint16_t kSocketRxReadPointerRegister = 0x0028u;
    static constexpr uint16_t kSocketInterruptMaskRegister = 0x002Cu;
    static constexpr uint16_t kSocketRxBufferSizeRegister = 0x001Eu;
    static constexpr uint16_t kSocketTxBufferSizeRegister = 0x001Fu;

    static constexpr uint8_t kModeReset = 0x80u;
    static constexpr uint8_t kSocketModeMacRaw = 0x04u;
    static constexpr uint8_t kSocketCommandOpen = 0x01u;
    static constexpr uint8_t kSocketCommandSend = 0x20u;
    static constexpr uint8_t kSocketCommandRecv = 0x40u;
    static constexpr uint8_t kSocketStatusMacRaw = 0x42u;
    static constexpr uint8_t kSocketInterruptReceiveMask = 0x04u;
    static constexpr uint8_t kSocketInterruptAllMask = 0x1Fu;
    static constexpr uint8_t kSocket0InterruptMask = 0x01u;
    static constexpr uint16_t kSocketBufferMask = 0x3FFFu;
    static constexpr uint16_t kMaxMacrawFrame = 1518u;

    bool select() const;
    void deselect() const;
    bool read_payload(uint8_t* out, size_t len) const;
    bool write_payload(const uint8_t* data, size_t len) const;

    bool write_socket_register(uint16_t address, uint8_t value);
    bool read_socket_register(uint16_t address, uint8_t* out);
    bool write_socket_u16(uint16_t address, uint16_t value);
    bool read_socket_u16(uint16_t address, uint16_t* out);
    bool exec_socket_command(uint8_t command, uint32_t timeout_ms = 20u);
    bool write_tx_buffer(uint16_t offset, const uint8_t* data, size_t len);
    bool read_rx_buffer(uint16_t offset, uint8_t* data, size_t len);

    bool dma_ready() const;
    void release_dma();

    SpiBus* spi_bus_ = nullptr;
    void* spi_controller_ = nullptr;
    GpioPin sck_pin_{};
    GpioPin mosi_pin_{};
    GpioPin miso_pin_{};
    GpioPin cs_pin_{};
    GpioPin int_pin_{};
    GpioPin rst_pin_{};
    int dma_tx_channel_ = -1;
    int dma_rx_channel_ = -1;
    bool dma_enabled_ = false;
    bool initialized_ = false;
    bool macraw_initialized_ = false;
};

}  // namespace prf::hal::wizchip
