#include "hal/wizchip/w5500_device.hpp"

#include <algorithm>

#include "hardware/dma.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"
#include "pico/time.h"

namespace {

spi_inst_t* as_spi(void* controller) {
    return static_cast<spi_inst_t*>(controller);
}

bool is_valid_buffer_size_kib(const uint8_t kib) {
    return kib == 0u || kib == 1u || kib == 2u || kib == 4u || kib == 8u || kib == 16u;
}

}  // namespace

namespace prf::hal::wizchip {

W5500Device::~W5500Device() {
    release_dma();
}

bool W5500Device::init(const Config& config) {
    initialized_ = false;
    macraw_initialized_ = false;
    spi_bus_ = nullptr;
    spi_controller_ = nullptr;
    release_dma();

    if (config.spi_bus == nullptr || config.spi_controller == nullptr) {
        return false;
    }

    spi_bus_ = config.spi_bus;
    spi_controller_ = config.spi_controller;
    sck_pin_.bind(config.sck_pin);
    mosi_pin_.bind(config.mosi_pin);
    miso_pin_.bind(config.miso_pin);
    cs_pin_.bind(config.cs_pin);
    int_pin_.bind(config.int_pin);
    rst_pin_.bind(config.rst_pin);

    if (!sck_pin_.valid() || !mosi_pin_.valid() || !miso_pin_.valid() || !cs_pin_.valid() || !rst_pin_.valid()) {
        return false;
    }

    if (!spi_bus_->init({
            .controller = spi_controller_,
            .baudrate_hz = config.spi_baudrate_hz,
            .sck_pin = &sck_pin_,
            .mosi_pin = &mosi_pin_,
            .miso_pin = &miso_pin_,
        })) {
        return false;
    }

    if (!cs_pin_.configure_output(true)) {
        return false;
    }
    if (int_pin_.valid() && !int_pin_.configure_input(GpioPin::Pull::Up)) {
        return false;
    }
    if (!rst_pin_.configure_output(true)) {
        return false;
    }

    dma_enabled_ = false;
    if (config.use_dma) {
        dma_tx_channel_ = dma_claim_unused_channel(false);
        dma_rx_channel_ = dma_claim_unused_channel(false);
        dma_enabled_ = dma_tx_channel_ >= 0 && dma_rx_channel_ >= 0;
        if (!dma_enabled_) {
            release_dma();
        }
    }

    initialized_ = true;
    return true;
}

bool W5500Device::ready() const {
    return initialized_ && spi_bus_ != nullptr && spi_bus_->ready() && spi_controller_ != nullptr;
}

bool W5500Device::hard_reset() {
    if (!ready()) {
        return false;
    }
    rst_pin_.set_low();
    sleep_ms(2);
    rst_pin_.set_high();
    sleep_ms(160);
    return true;
}

bool W5500Device::interrupt_pending() const {
    if (!ready() || !int_pin_.valid()) {
        return false;
    }
    return !int_pin_.read();
}

bool W5500Device::enable_interrupt_irq(
    prf::hal::GpioIrqBinding& binding,
    const prf::hal::GpioIrqBinding::Callback callback,
    void* const user_ctx
) const {
    if (!ready() || !int_pin_.valid()) {
        return false;
    }
    return binding.enable(int_pin_, static_cast<uint32_t>(prf::hal::GpioIrqBinding::Event::EdgeFall), callback, user_ctx);
}

bool W5500Device::select() const {
    if (!ready()) {
        return false;
    }
    cs_pin_.set_low();
    return true;
}

void W5500Device::deselect() const {
    if (!ready()) {
        return;
    }
    cs_pin_.set_high();
}

bool W5500Device::dma_ready() const {
    return dma_enabled_ && dma_tx_channel_ >= 0 && dma_rx_channel_ >= 0;
}

void W5500Device::release_dma() {
    if (dma_tx_channel_ >= 0) {
        dma_channel_unclaim(static_cast<uint>(dma_tx_channel_));
        dma_tx_channel_ = -1;
    }
    if (dma_rx_channel_ >= 0) {
        dma_channel_unclaim(static_cast<uint>(dma_rx_channel_));
        dma_rx_channel_ = -1;
    }
    dma_enabled_ = false;
}

bool W5500Device::read_payload(uint8_t* const out, const size_t len) const {
    if (!ready() || out == nullptr || len == 0u) {
        return false;
    }

    if (dma_ready()) {
        spi_inst_t* const spi = as_spi(spi_controller_);
        uint8_t dummy_tx = 0xFFu;
        uint8_t dummy_rx = 0u;

        dma_channel_config tx_cfg = dma_channel_get_default_config(static_cast<uint>(dma_tx_channel_));
        channel_config_set_transfer_data_size(&tx_cfg, DMA_SIZE_8);
        channel_config_set_dreq(&tx_cfg, spi_get_dreq(spi, true));
        channel_config_set_read_increment(&tx_cfg, false);
        channel_config_set_write_increment(&tx_cfg, false);

        dma_channel_config rx_cfg = dma_channel_get_default_config(static_cast<uint>(dma_rx_channel_));
        channel_config_set_transfer_data_size(&rx_cfg, DMA_SIZE_8);
        channel_config_set_dreq(&rx_cfg, spi_get_dreq(spi, false));
        channel_config_set_read_increment(&rx_cfg, false);
        channel_config_set_write_increment(&rx_cfg, true);

        dma_channel_configure(
            static_cast<uint>(dma_tx_channel_), &tx_cfg,
            &spi_get_hw(spi)->dr, &dummy_tx,
            static_cast<uint32_t>(len), false
        );
        dma_channel_configure(
            static_cast<uint>(dma_rx_channel_), &rx_cfg,
            out, &spi_get_hw(spi)->dr,
            static_cast<uint32_t>(len), false
        );
        dma_start_channel_mask((1u << dma_tx_channel_) | (1u << dma_rx_channel_));
        dma_channel_wait_for_finish_blocking(static_cast<uint>(dma_rx_channel_));
        if (dummy_rx) {
            dummy_rx = 0u;
        }
        return true;
    }

    constexpr size_t kChunkSize = 32u;
    uint8_t tx_chunk[kChunkSize];
    for (size_t i = 0; i < kChunkSize; ++i) {
        tx_chunk[i] = 0xFFu;
    }

    size_t offset = 0u;
    while (offset < len) {
        const size_t chunk = std::min(kChunkSize, len - offset);
        if (!spi_bus_->transfer(tx_chunk, out + offset, chunk)) {
            return false;
        }
        offset += chunk;
    }
    return true;
}

bool W5500Device::write_payload(const uint8_t* const data, const size_t len) const {
    if (!ready() || data == nullptr || len == 0u) {
        return false;
    }

    if (dma_ready()) {
        spi_inst_t* const spi = as_spi(spi_controller_);
        uint8_t dummy_rx = 0u;

        dma_channel_config tx_cfg = dma_channel_get_default_config(static_cast<uint>(dma_tx_channel_));
        channel_config_set_transfer_data_size(&tx_cfg, DMA_SIZE_8);
        channel_config_set_dreq(&tx_cfg, spi_get_dreq(spi, true));
        channel_config_set_read_increment(&tx_cfg, true);
        channel_config_set_write_increment(&tx_cfg, false);

        dma_channel_config rx_cfg = dma_channel_get_default_config(static_cast<uint>(dma_rx_channel_));
        channel_config_set_transfer_data_size(&rx_cfg, DMA_SIZE_8);
        channel_config_set_dreq(&rx_cfg, spi_get_dreq(spi, false));
        channel_config_set_read_increment(&rx_cfg, false);
        channel_config_set_write_increment(&rx_cfg, false);

        dma_channel_configure(
            static_cast<uint>(dma_tx_channel_), &tx_cfg,
            &spi_get_hw(spi)->dr, data,
            static_cast<uint32_t>(len), false
        );
        dma_channel_configure(
            static_cast<uint>(dma_rx_channel_), &rx_cfg,
            &dummy_rx, &spi_get_hw(spi)->dr,
            static_cast<uint32_t>(len), false
        );
        dma_start_channel_mask((1u << dma_tx_channel_) | (1u << dma_rx_channel_));
        dma_channel_wait_for_finish_blocking(static_cast<uint>(dma_rx_channel_));
        return true;
    }

    return spi_bus_->write(data, len);
}

bool W5500Device::read(const uint8_t block_select, const uint16_t address, uint8_t* const out, const size_t len) {
    if (!ready() || out == nullptr || len == 0u) {
        return false;
    }

    const uint8_t header[3] = {
        static_cast<uint8_t>((address >> 8) & 0xFFu),
        static_cast<uint8_t>(address & 0xFFu),
        static_cast<uint8_t>((block_select << 3) | kControlOmVdm),
    };

    if (!select()) {
        return false;
    }

    const bool ok = spi_bus_->write(header, sizeof(header)) && read_payload(out, len);
    deselect();
    return ok;
}

bool W5500Device::write(const uint8_t block_select, const uint16_t address, const uint8_t* const data, const size_t len) {
    if (!ready() || data == nullptr || len == 0u) {
        return false;
    }

    const uint8_t header[3] = {
        static_cast<uint8_t>((address >> 8) & 0xFFu),
        static_cast<uint8_t>(address & 0xFFu),
        static_cast<uint8_t>((block_select << 3) | kControlWriteMask | kControlOmVdm),
    };

    if (!select()) {
        return false;
    }

    const bool ok = spi_bus_->write(header, sizeof(header)) && write_payload(data, len);
    deselect();
    return ok;
}

bool W5500Device::read_u8(const uint8_t block_select, const uint16_t address, uint8_t* const out) {
    return read(block_select, address, out, 1u);
}

bool W5500Device::write_u8(const uint8_t block_select, const uint16_t address, const uint8_t value) {
    return write(block_select, address, &value, 1u);
}

bool W5500Device::read_u16(const uint8_t block_select, const uint16_t address, uint16_t* const out) {
    if (out == nullptr) {
        return false;
    }
    uint8_t raw[2] = {};
    if (!read(block_select, address, raw, sizeof(raw))) {
        return false;
    }
    *out = static_cast<uint16_t>((static_cast<uint16_t>(raw[0]) << 8) | static_cast<uint16_t>(raw[1]));
    return true;
}

bool W5500Device::write_u16(const uint8_t block_select, const uint16_t address, const uint16_t value) {
    const uint8_t raw[2] = {
        static_cast<uint8_t>((value >> 8) & 0xFFu),
        static_cast<uint8_t>(value & 0xFFu),
    };
    return write(block_select, address, raw, sizeof(raw));
}

bool W5500Device::read_common_u8(const uint16_t address, uint8_t* const out) {
    return read_u8(kCommonRegisterBlock, address, out);
}

bool W5500Device::write_common_u8(const uint16_t address, const uint8_t value) {
    return write_u8(kCommonRegisterBlock, address, value);
}

bool W5500Device::read_common_u16(const uint16_t address, uint16_t* const out) {
    return read_u16(kCommonRegisterBlock, address, out);
}

bool W5500Device::write_common_u16(const uint16_t address, const uint16_t value) {
    return write_u16(kCommonRegisterBlock, address, value);
}

bool W5500Device::read_version(uint8_t* const out_version) {
    return read_common_u8(kVersionRegister, out_version);
}

bool W5500Device::write_socket_register(const uint16_t address, const uint8_t value) {
    return write_u8(kSocket0RegisterBlock, address, value);
}

bool W5500Device::read_socket_register(const uint16_t address, uint8_t* const out) {
    return read_u8(kSocket0RegisterBlock, address, out);
}

bool W5500Device::write_socket_u16(const uint16_t address, const uint16_t value) {
    return write_u16(kSocket0RegisterBlock, address, value);
}

bool W5500Device::read_socket_u16(const uint16_t address, uint16_t* const out) {
    return read_u16(kSocket0RegisterBlock, address, out);
}

bool W5500Device::exec_socket_command(const uint8_t command, const uint32_t timeout_ms) {
    if (!write_socket_register(kSocketCommandRegister, command)) {
        return false;
    }
    const absolute_time_t deadline = make_timeout_time_ms(timeout_ms);
    uint8_t value = 0xFFu;
    do {
        if (!read_socket_register(kSocketCommandRegister, &value)) {
            return false;
        }
        if (value == 0u) {
            return true;
        }
    } while (!time_reached(deadline));
    return false;
}

bool W5500Device::initialize_macraw() {
    return initialize_macraw(RuntimeConfig{});
}

bool W5500Device::initialize_macraw(const RuntimeConfig& config) {
    if (!ready()) {
        return false;
    }
    if (!is_valid_buffer_size_kib(config.socket0_tx_kib) || !is_valid_buffer_size_kib(config.socket0_rx_kib)) {
        return false;
    }
    if (config.socket0_tx_kib > 16u || config.socket0_rx_kib > 16u) {
        return false;
    }

    if (!hard_reset()) {
        return false;
    }
    if (!write_common_u8(kModeRegister, kModeReset)) {
        return false;
    }
    sleep_ms(2);
    if (!write_common_u16(kRetryTimeRegister, config.retry_time_100us)) {
        return false;
    }
    if (!write_common_u8(kRetryCountRegister, config.retry_count)) {
        return false;
    }
    if (!write(kCommonRegisterBlock, kSourceHardwareAddressRegister, config.mac_address.data(), config.mac_address.size())) {
        return false;
    }
    if (!write_common_u8(kInterruptRegister, 0xFFu)) {
        return false;
    }

    if (!write_socket_register(kSocketTxBufferSizeRegister, config.socket0_tx_kib)) {
        return false;
    }
    if (!write_socket_register(kSocketRxBufferSizeRegister, config.socket0_rx_kib)) {
        return false;
    }
    for (uint8_t s = 1u; s < 8u; ++s) {
        const uint8_t socket_block = static_cast<uint8_t>(kSocket0RegisterBlock + (4u * s));
        if (!write_u8(socket_block, kSocketTxBufferSizeRegister, 0u)) {
            return false;
        }
        if (!write_u8(socket_block, kSocketRxBufferSizeRegister, 0u)) {
            return false;
        }
    }

    if (!write_socket_register(kSocketModeRegister, kSocketModeMacRaw)) {
        return false;
    }
    if (!write_socket_register(kSocketInterruptRegister, kSocketInterruptAllMask)) {
        return false;
    }
    if (!write_socket_register(kSocketInterruptMaskRegister, kSocketInterruptReceiveMask)) {
        return false;
    }
    if (!write_common_u8(kSocketInterruptMaskCommonRegister, kSocket0InterruptMask)) {
        return false;
    }
    if (!exec_socket_command(kSocketCommandOpen)) {
        return false;
    }

    uint8_t socket_status = 0u;
    if (!read_socket_register(kSocketStatusRegister, &socket_status)) {
        return false;
    }
    if (socket_status != kSocketStatusMacRaw) {
        return false;
    }

    macraw_initialized_ = true;
    return true;
}

bool W5500Device::write_tx_buffer(const uint16_t offset, const uint8_t* const data, const size_t len) {
    if (len == 0u) {
        return true;
    }
    const uint16_t ring_offset = static_cast<uint16_t>(offset & kSocketBufferMask);
    const uint16_t max_contiguous = static_cast<uint16_t>((kSocketBufferMask + 1u) - ring_offset);
    const size_t first_len = std::min(len, static_cast<size_t>(max_contiguous));
    if (!write(kSocket0TxBufferBlock, ring_offset, data, first_len)) {
        return false;
    }
    if (first_len < len) {
        return write(kSocket0TxBufferBlock, 0u, data + first_len, len - first_len);
    }
    return true;
}

bool W5500Device::read_rx_buffer(const uint16_t offset, uint8_t* const data, const size_t len) {
    if (len == 0u) {
        return true;
    }
    const uint16_t ring_offset = static_cast<uint16_t>(offset & kSocketBufferMask);
    const uint16_t max_contiguous = static_cast<uint16_t>((kSocketBufferMask + 1u) - ring_offset);
    const size_t first_len = std::min(len, static_cast<size_t>(max_contiguous));
    if (!read(kSocket0RxBufferBlock, ring_offset, data, first_len)) {
        return false;
    }
    if (first_len < len) {
        return read(kSocket0RxBufferBlock, 0u, data + first_len, len - first_len);
    }
    return true;
}

bool W5500Device::macraw_send_frame(const uint8_t* const frame, const size_t frame_len, const uint32_t timeout_ms) {
    if (!macraw_initialized_ || frame == nullptr || frame_len == 0u || frame_len > kMaxMacrawFrame) {
        return false;
    }

    const absolute_time_t deadline = make_timeout_time_ms(timeout_ms);
    uint16_t free_size = 0u;
    do {
        if (!read_socket_u16(kSocketTxFreeSizeRegister, &free_size)) {
            return false;
        }
        if (free_size >= frame_len) {
            break;
        }
    } while (!time_reached(deadline));
    if (free_size < frame_len) {
        return false;
    }

    uint16_t tx_wr = 0u;
    if (!read_socket_u16(kSocketTxWritePointerRegister, &tx_wr)) {
        return false;
    }
    if (!write_tx_buffer(tx_wr, frame, frame_len)) {
        return false;
    }
    tx_wr = static_cast<uint16_t>(tx_wr + frame_len);
    if (!write_socket_u16(kSocketTxWritePointerRegister, tx_wr)) {
        return false;
    }
    return exec_socket_command(kSocketCommandSend, timeout_ms);
}

bool W5500Device::macraw_receive_frame(
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_len,
    const uint32_t timeout_ms
) {
    if (out_len != nullptr) {
        *out_len = 0u;
    }
    if (!macraw_initialized_ || out_frame == nullptr || out_len == nullptr || out_capacity == 0u) {
        return false;
    }

    const absolute_time_t deadline = make_timeout_time_ms(timeout_ms);
    uint16_t rx_size = 0u;
    do {
        if (!read_socket_u16(kSocketRxReceivedSizeRegister, &rx_size)) {
            return false;
        }
        if (rx_size >= 2u) {
            break;
        }
    } while (!time_reached(deadline));
    if (rx_size < 2u) {
        return false;
    }

    uint16_t rx_rd = 0u;
    if (!read_socket_u16(kSocketRxReadPointerRegister, &rx_rd)) {
        return false;
    }

    uint8_t len_header[2] = {};
    if (!read_rx_buffer(rx_rd, len_header, sizeof(len_header))) {
        return false;
    }
    rx_rd = static_cast<uint16_t>(rx_rd + sizeof(len_header));
    const uint16_t packet_len = static_cast<uint16_t>((static_cast<uint16_t>(len_header[0]) << 8) | len_header[1]);
    if (packet_len < 2u) {
        const uint16_t payload_available = (rx_size >= 2u) ? static_cast<uint16_t>(rx_size - 2u) : 0u;
        rx_rd = static_cast<uint16_t>(rx_rd + payload_available);
        (void)write_socket_u16(kSocketRxReadPointerRegister, rx_rd);
        (void)exec_socket_command(kSocketCommandRecv, timeout_ms);
        return false;
    }
    const uint16_t frame_len = static_cast<uint16_t>(packet_len - 2u);
    if (frame_len == 0u || frame_len > kMaxMacrawFrame) {
        const uint16_t payload_available = (rx_size >= 2u) ? static_cast<uint16_t>(rx_size - 2u) : 0u;
        const uint16_t drop_len = std::min<uint16_t>(frame_len, payload_available);
        rx_rd = static_cast<uint16_t>(rx_rd + drop_len);
        (void)write_socket_u16(kSocketRxReadPointerRegister, rx_rd);
        (void)exec_socket_command(kSocketCommandRecv, timeout_ms);
        return false;
    }
    if (frame_len > out_capacity) {
        const uint16_t payload_available = (rx_size >= 2u) ? static_cast<uint16_t>(rx_size - 2u) : 0u;
        const uint16_t drop_len = std::min<uint16_t>(frame_len, payload_available);
        rx_rd = static_cast<uint16_t>(rx_rd + drop_len);
        (void)write_socket_u16(kSocketRxReadPointerRegister, rx_rd);
        (void)exec_socket_command(kSocketCommandRecv, timeout_ms);
        return false;
    }
    if (rx_size < packet_len) {
        return false;
    }

    if (!read_rx_buffer(rx_rd, out_frame, frame_len)) {
        return false;
    }
    rx_rd = static_cast<uint16_t>(rx_rd + frame_len);
    if (!write_socket_u16(kSocketRxReadPointerRegister, rx_rd)) {
        return false;
    }
    if (!exec_socket_command(kSocketCommandRecv, timeout_ms)) {
        return false;
    }
    *out_len = frame_len;
    return true;
}

bool W5500Device::macraw_ack_receive() {
    if (!macraw_initialized_) {
        return false;
    }
    return exec_socket_command(kSocketCommandRecv);
}

bool W5500Device::macraw_interrupt_pending() const {
    if (!macraw_initialized_) {
        return false;
    }
    return interrupt_pending();
}

}  // namespace prf::hal::wizchip
