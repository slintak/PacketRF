#pragma once

#include <cstddef>
#include <cstdint>
#include <array>

#include "hal/gpio_pin.hpp"
#include "hal/spi_bus.hpp"
#include "npr/phy/radio_profile_registry.hpp"

namespace npr::rf {

/// Hardware bindings required by SI4463 driver.
struct Si4463Hal final {
    prf::hal::SpiBus* spi_bus = nullptr;
    prf::hal::GpioPin* cs_pin = nullptr;
    prf::hal::GpioPin* nirq_pin = nullptr;
    prf::hal::GpioPin* gpio0_pin = nullptr;
    prf::hal::GpioPin* gpio1_pin = nullptr;
    prf::hal::GpioPin* sdn_pin = nullptr;
};

/// Runtime-configurable SI4463 radio parameters layered over profile defaults.
struct Si4463Config final {
    /// Role selects TX/RX split mapping for center+shift frequencies.
    /// `true` => master (TX=center, RX=center+shift), `false` => slave.
    bool role_is_master = false;
    uint8_t network_id = 0;
    uint8_t tx_power = 0x7F;
    float center_frequency_mhz = 437.0f;
    float freq_shift_mhz = 0.0f;
    uint8_t rx_channel = 0;
    uint8_t tx_channel = 0;
    uint16_t max_field2_size = 345;
    uint8_t tx_fifo_threshold = 90;
    uint8_t rx_fifo_threshold = 90;
};

/// Timing telemetry collected from one TX call for slot-edge diagnostics.
struct Si4463TxTelemetry final {
    // Timestamp when transmit_packet() was entered by caller.
    uint64_t call_start_us = 0;
    // Timestamp immediately before issuing START_TX command to SI4463.
    // Slave PHY uses this to measure slot-edge timing error against scheduled slot start.
    uint64_t start_tx_cmd_us = 0;
    // Timestamp when TX completion was observed (or timeout path finished).
    uint64_t tx_done_us = 0;
    // True if SI4463 reported packet-sent interrupt before timeout.
    bool sent = false;
};

/// Thin SI4463 device driver (SPI command path + FIFO RX/TX streaming).
/// Contains only hardware-facing behavior; protocol policy is handled above this layer.
class Si4463Device final {
public:
    /// Initializes chip and applies profile/config.
    bool init(const Si4463Hal& hal, const RadioProfile& profile, const Si4463Config& config);
    /// Forces radio into RX state.
    bool start_rx();
    /// Sends one full frame using TX FIFO streaming.
    /// @param frame On-air bytes to transmit.
    /// @param frame_size Number of bytes in @p frame.
    /// @param preamble_bytes Requested preamble length for this transmit.
    /// @param timeout_us Timeout for TX completion wait.
    /// @param telemetry Optional timing output.
    /// @return `true` when packet-sent IRQ was observed before timeout.
    bool transmit_packet(
        const uint8_t* frame,
        size_t frame_size,
        uint8_t preamble_bytes,
        uint32_t timeout_us,
        Si4463TxTelemetry* telemetry = nullptr
    );
    /// Prepares SI4463 for a burst of one or more TX packets.
    /// Performs preamble/state/fifo/hop setup once.
    bool begin_tx_session(uint8_t preamble_bytes);
    /// Updates preamble length while TX session is active.
    bool set_tx_session_preamble(uint8_t preamble_bytes);
    /// Sends one packet while TX session is already prepared.
    bool transmit_packet_in_session(
        const uint8_t* frame,
        size_t frame_size,
        uint32_t timeout_us,
        Si4463TxTelemetry* telemetry = nullptr
    );
    /// Returns radio back to RX and closes TX session.
    void end_tx_session();
    /// Reads one fully assembled RX packet from internal assembly buffer.
    bool read_rx_packet(uint8_t* out, size_t out_capacity, size_t* out_size);
    /// Reads and clears interrupt pending groups.
    bool read_interrupt_status(uint8_t* ph_pend, uint8_t* modem_pend, uint8_t* chip_pend);
    /// Reads fast response register mirror (FRR4).
    bool read_fast_response(uint8_t* frr4_out);
    /// Polls IRQ pin level if available.
    bool poll_irq_line_active() const;
    /// `true` when partial RX packet bytes are buffered and waiting completion.
    bool rx_assembly_pending() const;
    /// `true` when device is initialized and HAL bindings are valid.
    bool healthy() const;

private:
    /// Internal low-level helpers for FIFO handling, SPI commands and profile setup.
    bool read_fifo_counts(uint8_t* rx_fifo_count, uint8_t* tx_fifo_space, bool reset);
    void reset_rx_assembly();
    bool drain_rx_fifo_to_assembly();
    bool extract_assembled_packet(uint8_t* out, size_t out_capacity, size_t* out_size);
    bool setup_bus();
    bool hardware_reset();
    bool configure_profile();
    bool post_configure();
    bool program_frequency();
    bool set_rx_hop();
    bool set_tx_hop();
    bool set_tx_preamble(uint8_t preamble_bytes);
    bool switch_to_rx();
    bool fifo_reset();
    bool change_state(uint8_t state);
    bool wait_for_cts(uint32_t timeout_loops);
    bool send_command(const uint8_t* data, size_t size);
    bool read_command_response(uint8_t* out, size_t size, uint32_t timeout_loops);
    bool command(const uint8_t* request, size_t request_size, uint8_t* response, size_t response_size, uint32_t timeout_loops);
    bool apply_config_blob(const uint8_t* blob, size_t blob_size);
    bool read_rx_fifo(uint8_t* out, size_t size);
    bool write_tx_fifo(const uint8_t* data, size_t size);
    bool start_tx(uint8_t channel, uint16_t size);
    bool get_part_info();
    bool compute_frequency_commands();
    static bool is_valid_pin(const prf::hal::GpioPin* pin);
    static uint32_t pin_number_or_invalid(const prf::hal::GpioPin* pin);

private:
    Si4463Hal hal_{};
    const RadioProfile* profile_ = nullptr;
    Si4463Config config_{};
    bool initialized_ = false;
    bool tx_session_active_ = false;
    uint8_t tx_session_preamble_bytes_ = 0u;
    uint8_t rx_hop_cmd_[7]{};
    uint8_t tx_hop_cmd_[9]{};
    // RX packet assembly buffer used when SI4463 raises FIFO-almost-full IRQ
    // before packet-received IRQ on longer frames.
    std::array<uint8_t, 512> rx_assembly_{};
    size_t rx_assembly_size_ = 0;
    size_t rx_expected_total_bytes_ = 0;  // includes length prefix byte
    uint8_t rx_assembly_overflow_streak_ = 0u;
};

}  // namespace npr::rf
