#include "npr/phy/si4463_device.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "hal/time.hpp"
#include "logger/logger.hpp"

namespace {

constexpr uint8_t kReadCmdBuff = 0x44;
constexpr uint8_t kCmdGetIntStatus = 0x20;
constexpr uint8_t kCmdStartTx = 0x31;
constexpr uint8_t kCmdStartRx = 0x32;
constexpr uint8_t kCmdChangeState = 0x34;
constexpr uint8_t kCmdFifoInfo = 0x15;
constexpr uint8_t kCmdWriteTxFifo = 0x66;
constexpr uint8_t kCmdReadRxFifo = 0x77;
constexpr uint16_t kSi4463OffsetSize = 90;
constexpr uint8_t kRxAssemblyOverflowStreakLimit = 16u;
constexpr uint16_t kPartSi4460 = 0x4460;
constexpr uint16_t kPartSi4461 = 0x4461;
constexpr uint16_t kPartSi4463 = 0x4463;
constexpr uint16_t kPartSi4464 = 0x4464;

constexpr std::array<uint8_t, 16> kNetworkSyncHash{
    0x33, 0x36, 0x39, 0x3C, 0x63, 0x66, 0x69, 0x6C,
    0x93, 0x96, 0x99, 0x9C, 0xC3, 0xC6, 0xC9, 0xCC,
};

uint32_t pick_noutdiv(const float freq_mhz) {
    return (freq_mhz < 200.0f) ? 24u : 8u;
}

bool looks_like_invalid_part_info(const uint8_t (&rsp)[8]) {
    const bool all_ff = std::all_of(std::begin(rsp), std::end(rsp), [](const uint8_t b) { return b == 0xFFu; });
    const bool all_00 = std::all_of(std::begin(rsp), std::end(rsp), [](const uint8_t b) { return b == 0x00u; });
    if (all_ff || all_00) {
        return true;
    }
    const uint16_t part = static_cast<uint16_t>(static_cast<uint16_t>(rsp[1]) << 8u) | static_cast<uint16_t>(rsp[2]);
    return part != kPartSi4460 && part != kPartSi4461 && part != kPartSi4463 && part != kPartSi4464;
}

}  // namespace

namespace npr::rf {

bool Si4463Device::is_valid_pin(const prf::hal::GpioPin* const pin) {
    return pin != nullptr && pin->valid();
}

uint32_t Si4463Device::pin_number_or_invalid(const prf::hal::GpioPin* const pin) {
    if (!is_valid_pin(pin)) {
        return prf::hal::GpioPin::kInvalidPin;
    }
    return pin->number();
}

bool Si4463Device::init(const Si4463Hal& hal, const RadioProfile& profile, const Si4463Config& config) {
    hal_ = hal;
    profile_ = &profile;
    config_ = config;
    initialized_ = false;
    tx_session_active_ = false;
    tx_session_preamble_bytes_ = 0u;
    rx_assembly_overflow_streak_ = 0u;

    if (hal_.spi_bus == nullptr || !hal_.spi_bus->ready()) {
        PRF_LOG_ERROR("si4463: spi bus is null");
        return false;
    }
    if (!is_valid_pin(hal_.cs_pin)) {
        PRF_LOG_ERROR("si4463: invalid CS pin");
        return false;
    }
    if (profile_ == nullptr || profile_->si4463_config == nullptr || profile_->si4463_config_size == 0) {
        PRF_LOG_ERROR("si4463: missing radio profile blob");
        return false;
    }

    if (!setup_bus()) {
        return false;
    }
    reset_rx_assembly();
    if (!hardware_reset()) {
        return false;
    }
    if (!get_part_info()) {
        PRF_LOG_ERROR("si4463: PART_INFO failed");
        return false;
    }
    if (!configure_profile()) {
        PRF_LOG_ERROR("si4463: profile setup failed");
        return false;
    }
    if (!post_configure()) {
        PRF_LOG_ERROR("si4463: post-config failed");
        return false;
    }
    if (!program_frequency()) {
        PRF_LOG_ERROR("si4463: frequency setup failed");
        return false;
    }
    if (!switch_to_rx()) {
        PRF_LOG_ERROR("si4463: initial RX start failed");
        return false;
    }

    initialized_ = true;
    PRF_LOG_INFO(
        "si4463: init done spi=%s cs=%u nirq=%u gpio0=%u gpio1=%u sdn=%u role=%s freq=%.3fMHz shift=%.3fMHz",
        hal_.spi_bus->label(),
        static_cast<unsigned>(pin_number_or_invalid(hal_.cs_pin)),
        static_cast<unsigned>(pin_number_or_invalid(hal_.nirq_pin)),
        static_cast<unsigned>(pin_number_or_invalid(hal_.gpio0_pin)),
        static_cast<unsigned>(pin_number_or_invalid(hal_.gpio1_pin)),
        static_cast<unsigned>(pin_number_or_invalid(hal_.sdn_pin)),
        config_.role_is_master ? "master" : "slave",
        static_cast<double>(config_.center_frequency_mhz),
        static_cast<double>(config_.freq_shift_mhz)
    );
    return true;
}

bool Si4463Device::setup_bus() {
    if (!hal_.cs_pin->configure_output(true)) {
        return false;
    }

    if (is_valid_pin(hal_.nirq_pin)) {
        (void)hal_.nirq_pin->configure_input(prf::hal::GpioPin::Pull::Up);
    }
    if (is_valid_pin(hal_.gpio0_pin)) {
        (void)hal_.gpio0_pin->configure_input(prf::hal::GpioPin::Pull::None);
    }
    if (is_valid_pin(hal_.gpio1_pin)) {
        (void)hal_.gpio1_pin->configure_input(prf::hal::GpioPin::Pull::None);
    }
    if (is_valid_pin(hal_.sdn_pin)) {
        (void)hal_.sdn_pin->configure_output(false);
    }

    return true;
}

bool Si4463Device::hardware_reset() {
    if (!is_valid_pin(hal_.sdn_pin)) {
        prf::hal::time::sleep_ms(10);
        return true;
    }
    hal_.sdn_pin->set_low();
    prf::hal::time::sleep_ms(10);
    hal_.sdn_pin->set_high();
    prf::hal::time::sleep_ms(20);
    hal_.sdn_pin->set_low();
    prf::hal::time::sleep_ms(50);
    return true;
}

bool Si4463Device::wait_for_cts(const uint32_t timeout_loops) {
    const uint8_t tx[2] = {kReadCmdBuff, 0x00};
    uint8_t rx[2] = {0x00, 0x00};
    for (uint32_t i = 0; i < timeout_loops; ++i) {
        hal_.cs_pin->set_low();
        const bool ok = hal_.spi_bus->transfer(tx, rx, 2u);
        hal_.cs_pin->set_high();
        if (!ok) {
            return false;
        }
        if (rx[1] == 0xFF) {
            return true;
        }
        prf::hal::time::sleep_us(20);
    }
    return false;
}

bool Si4463Device::send_command(const uint8_t* data, const size_t size) {
    if (data == nullptr || size == 0) {
        return false;
    }
    hal_.cs_pin->set_low();
    const bool ok = hal_.spi_bus->write(data, size);
    hal_.cs_pin->set_high();
    if (!ok) {
        return false;
    }
    prf::hal::time::sleep_us(1);
    return true;
}

bool Si4463Device::read_command_response(uint8_t* out, const size_t size, const uint32_t timeout_loops) {
    const uint8_t cts_req[2] = {kReadCmdBuff, 0x00};
    uint8_t cts_rsp[2] = {0x00, 0x00};
    std::array<uint8_t, 64> rx_shift{};
    for (uint32_t i = 0; i < timeout_loops; ++i) {
        hal_.cs_pin->set_low();
        const bool cts_ok = hal_.spi_bus->transfer(cts_req, cts_rsp, 2u);
        if (!cts_ok) {
            hal_.cs_pin->set_high();
            return false;
        }
        if (cts_rsp[1] == 0xFF) {
            if (size > 0) {
                if (out == nullptr || size > rx_shift.size()) {
                    hal_.cs_pin->set_high();
                    return false;
                }
                std::array<uint8_t, 64> zeros{};
                if (!hal_.spi_bus->transfer(zeros.data(), rx_shift.data(), size)) {
                    hal_.cs_pin->set_high();
                    return false;
                }
                std::copy_n(rx_shift.data(), size, out);
            }
            hal_.cs_pin->set_high();
            prf::hal::time::sleep_us(1);
            return true;
        }
        hal_.cs_pin->set_high();
        prf::hal::time::sleep_us(20);
    }
    return false;
}

bool Si4463Device::command(
    const uint8_t* request,
    const size_t request_size,
    uint8_t* response,
    const size_t response_size,
    const uint32_t timeout_loops
) {
    return send_command(request, request_size) && read_command_response(response, response_size, timeout_loops);
}

bool Si4463Device::apply_config_blob(const uint8_t* blob, const size_t blob_size) {
    size_t pos = 0;
    while (pos < blob_size) {
        const uint8_t cmd_len = blob[pos++];
        if (cmd_len == 0) {
            return true;
        }
        if ((pos + cmd_len) > blob_size) {
            return false;
        }
        if (!command(blob + pos, cmd_len, nullptr, 0, 30'000)) {
            return false;
        }
        pos += cmd_len;
    }
    return false;
}

bool Si4463Device::get_part_info() {
    const uint8_t cmd = 0x01;
    uint8_t rsp[8]{};
    if (!command(&cmd, 1, rsp, sizeof(rsp), 3'000)) {
        return false;
    }
    PRF_LOG_INFO(
        "si4463: part_info=%02X %02X %02X %02X %02X %02X %02X %02X",
        static_cast<unsigned>(rsp[0]),
        static_cast<unsigned>(rsp[1]),
        static_cast<unsigned>(rsp[2]),
        static_cast<unsigned>(rsp[3]),
        static_cast<unsigned>(rsp[4]),
        static_cast<unsigned>(rsp[5]),
        static_cast<unsigned>(rsp[6]),
        static_cast<unsigned>(rsp[7])
    );
    if (looks_like_invalid_part_info(rsp)) {
        const uint16_t part = static_cast<uint16_t>(static_cast<uint16_t>(rsp[1]) << 8u) | static_cast<uint16_t>(rsp[2]);
        PRF_LOG_ERROR(
            "si4463: invalid PART_INFO response (part=0x%04X expected one of 446x family), radio init aborted",
            static_cast<unsigned>(part)
        );
        return false;
    }
    return true;
}

bool Si4463Device::configure_profile() {
    PRF_LOG_INFO(
        "si4463: applying profile mod=%u blob=%luB",
        static_cast<unsigned>(profile_->modulation_id),
        static_cast<unsigned long>(profile_->si4463_config_size)
    );
    if (!apply_config_blob(profile_->si4463_config, profile_->si4463_config_size)) {
        return false;
    }
    return true;
}

bool Si4463Device::post_configure() {
    const uint8_t global_cfg[] = {0x11, 0x00, 0x01, 0x03, 0x10};
    if (!command(global_cfg, sizeof(global_cfg), nullptr, 0, 2'000)) {
        return false;
    }

    uint8_t field2_cfg[] = {0x11, 0x12, 0x02, 0x11, 0x00, 0xFF};
    field2_cfg[4] = static_cast<uint8_t>((config_.max_field2_size >> 8) & 0x1F);
    field2_cfg[5] = static_cast<uint8_t>(config_.max_field2_size & 0xFF);
    if (!command(field2_cfg, sizeof(field2_cfg), nullptr, 0, 2'000)) {
        return false;
    }

    uint8_t fifo_th[] = {0x11, 0x12, 0x02, 0x0B, config_.tx_fifo_threshold, config_.rx_fifo_threshold};
    if (!command(fifo_th, sizeof(fifo_th), nullptr, 0, 2'000)) {
        return false;
    }

    uint8_t sync_word[] = {0x11, 0x11, 0x01, 0x03, 0x00};
    sync_word[4] = kNetworkSyncHash[config_.network_id & 0x0Fu];
    if (!command(sync_word, sizeof(sync_word), nullptr, 0, 2'000)) {
        return false;
    }

    uint8_t pa_cfg[] = {0x11, 0x22, 0x01, 0x01, static_cast<uint8_t>(config_.tx_power & 0x7Fu)};
    if (!command(pa_cfg, sizeof(pa_cfg), nullptr, 0, 2'000)) {
        return false;
    }
    return true;
}

bool Si4463Device::compute_frequency_commands() {
    // Use role-dependent split:
    // - master: TX on center (downlink), RX on center+shift (uplink)
    // - slave:  RX on center (downlink), TX on center+shift (uplink)
    const float freq_center = config_.center_frequency_mhz;
    const float freq_shifted = config_.center_frequency_mhz + config_.freq_shift_mhz;
    const float freq_rx = config_.role_is_master ? freq_shifted : freq_center;
    const float freq_tx = config_.role_is_master ? freq_center : freq_shifted;
    const uint32_t noutdiv = pick_noutdiv(config_.center_frequency_mhz);

    const auto fill = [&](const float freq_mhz, const bool tx) {
        const float fc_int_f = (freq_mhz * static_cast<float>(noutdiv)) / 60.0f;
        uint32_t fc_int = static_cast<uint32_t>(fc_int_f);
        fc_int = (fc_int > 0u) ? (fc_int - 1u) : 0u;
        const float fc_frac_f = (fc_int_f - static_cast<float>(fc_int)) * 524288.0f;
        const uint32_t fc_frac = static_cast<uint32_t>(std::max(0.0f, fc_frac_f));

        float vco_f = 0.0f;
        if (tx) {
            vco_f = (freq_mhz * 32.0f / 60.0f) * static_cast<float>(noutdiv);
        } else {
            vco_f = (freq_mhz * 32.0f / 60.0f - 32.0f / 128.0f) * static_cast<float>(noutdiv);
        }
        const uint32_t vco = static_cast<uint32_t>(std::max(0.0f, vco_f));

        if (tx) {
            tx_hop_cmd_[0] = 0x37;
            tx_hop_cmd_[1] = static_cast<uint8_t>(fc_int & 0xFF);
            tx_hop_cmd_[2] = static_cast<uint8_t>((fc_frac >> 16) & 0xFF);
            tx_hop_cmd_[3] = static_cast<uint8_t>((fc_frac >> 8) & 0xFF);
            tx_hop_cmd_[4] = static_cast<uint8_t>(fc_frac & 0xFF);
            tx_hop_cmd_[5] = static_cast<uint8_t>((vco >> 8) & 0xFF);
            tx_hop_cmd_[6] = static_cast<uint8_t>(vco & 0xFF);
            tx_hop_cmd_[7] = 0x00;
            tx_hop_cmd_[8] = 0x64;
        } else {
            rx_hop_cmd_[0] = 0x36;
            rx_hop_cmd_[1] = static_cast<uint8_t>(fc_int & 0xFF);
            rx_hop_cmd_[2] = static_cast<uint8_t>((fc_frac >> 16) & 0xFF);
            rx_hop_cmd_[3] = static_cast<uint8_t>((fc_frac >> 8) & 0xFF);
            rx_hop_cmd_[4] = static_cast<uint8_t>(fc_frac & 0xFF);
            rx_hop_cmd_[5] = static_cast<uint8_t>((vco >> 8) & 0xFF);
            rx_hop_cmd_[6] = static_cast<uint8_t>(vco & 0xFF);
        }
    };

    fill(freq_rx, false);
    fill(freq_tx, true);
    return true;
}

bool Si4463Device::program_frequency() {
    if (!compute_frequency_commands()) {
        return false;
    }

    // Program base FREQ_CONTROL to the TX path frequency.
    // This keeps TX stable even if START_TX paths re-assert base tuning.
    const float freq_base_mhz = config_.role_is_master ? config_.center_frequency_mhz
                                                       : (config_.center_frequency_mhz + config_.freq_shift_mhz);
    const uint32_t noutdiv = pick_noutdiv(freq_base_mhz);
    const float step_mhz = 10.0f;
    const float fc_int_f = (freq_base_mhz * static_cast<float>(noutdiv)) / 60.0f;
    uint32_t fc_int = static_cast<uint32_t>(fc_int_f);
    fc_int = (fc_int > 0u) ? (fc_int - 1u) : 0u;
    const float fc_frac_f = (fc_int_f - static_cast<float>(fc_int)) * 524288.0f;
    const uint32_t fc_frac = static_cast<uint32_t>(std::max(0.0f, fc_frac_f));
    const uint32_t step_size = static_cast<uint32_t>(524288.0f * step_mhz / 7.5f);

    uint8_t freq_cfg[] = {
        0x11, 0x40, 0x06, 0x00,
        static_cast<uint8_t>(fc_int & 0xFF),
        static_cast<uint8_t>((fc_frac >> 16) & 0xFF),
        static_cast<uint8_t>((fc_frac >> 8) & 0xFF),
        static_cast<uint8_t>(fc_frac & 0xFF),
        static_cast<uint8_t>((step_size >> 8) & 0xFF),
        static_cast<uint8_t>(step_size & 0xFF),
    };
    if (!command(freq_cfg, sizeof(freq_cfg), nullptr, 0, 2'000)) {
        return false;
    }
    PRF_LOG_INFO(
        "si4463: base freq programmed to %.3fMHz (role=%s center=%.3fMHz shift=%.3fMHz)",
        static_cast<double>(freq_base_mhz),
        config_.role_is_master ? "master" : "slave",
        static_cast<double>(config_.center_frequency_mhz),
        static_cast<double>(config_.freq_shift_mhz)
    );
    return true;
}

bool Si4463Device::set_rx_hop() {
    return command(rx_hop_cmd_, sizeof(rx_hop_cmd_), nullptr, 0, 2'000);
}

bool Si4463Device::set_tx_hop() {
    return command(tx_hop_cmd_, sizeof(tx_hop_cmd_), nullptr, 0, 2'000);
}

bool Si4463Device::set_tx_preamble(const uint8_t preamble_bytes) {
    uint8_t cmd[] = {0x11, 0x10, 0x01, 0x00, preamble_bytes};
    return command(cmd, sizeof(cmd), nullptr, 0, 2'000);
}

bool Si4463Device::fifo_reset() {
    const uint8_t cmd[] = {kCmdFifoInfo, 0x03};
    uint8_t rsp[2]{};
    const bool ok = command(cmd, sizeof(cmd), rsp, sizeof(rsp), 2'000);
    if (ok) {
        reset_rx_assembly();
    }
    return ok;
}

bool Si4463Device::change_state(const uint8_t state) {
    uint8_t cmd[] = {kCmdChangeState, state};
    return command(cmd, sizeof(cmd), nullptr, 0, 2'000);
}

bool Si4463Device::start_tx(const uint8_t channel, const uint16_t size) {
    uint8_t cmd[] = {
        kCmdStartTx,
        channel,
        0x50,
        static_cast<uint8_t>((size >> 8) & 0x1F),
        static_cast<uint8_t>(size & 0xFF),
        0x00,
        0x00,
        0x00,
    };
    return send_command(cmd, sizeof(cmd));
}

bool Si4463Device::start_rx() {
    uint8_t cmd[] = {kCmdStartRx, config_.rx_channel, 0x00, 0x00, 0x00, 0x08, 0x08, 0x08};
    if (!command(cmd, sizeof(cmd), nullptr, 0, 2'000)) {
        return false;
    }
    // Keep ordering START_RX first, then RX_HOP.
    // Some SI446x paths can re-assert base frequency on START_RX; applying
    // RX_HOP afterwards guarantees role-dependent shifted RX is active.
    if (!set_rx_hop()) {
        return false;
    }
    uint8_t ph = 0;
    uint8_t modem = 0;
    uint8_t chip = 0;
    (void)read_interrupt_status(&ph, &modem, &chip);
    return true;
}

bool Si4463Device::switch_to_rx() {
    reset_rx_assembly();
    if (!fifo_reset()) {
        return false;
    }
    if (!start_rx()) {
        return false;
    }
    return true;
}

bool Si4463Device::write_tx_fifo(const uint8_t* data, const size_t size) {
    if (data == nullptr || size == 0 || size > 381) {
        return false;
    }
    std::array<uint8_t, 385> tx{};
    tx[0] = kCmdWriteTxFifo;
    std::copy_n(data, size, tx.data() + 1);
    return send_command(tx.data(), size + 1);
}

bool Si4463Device::read_rx_fifo(uint8_t* out, const size_t size) {
    if (out == nullptr || size == 0) {
        return false;
    }
    std::array<uint8_t, 385> zeros{};
    std::array<uint8_t, 385> rx{};
    if (size + 1 > zeros.size()) {
        return false;
    }
    zeros[0] = kCmdReadRxFifo;
    hal_.cs_pin->set_low();
    const bool ok = hal_.spi_bus->transfer(zeros.data(), rx.data(), size + 1u);
    hal_.cs_pin->set_high();
    if (!ok) {
        return false;
    }
    std::copy_n(rx.data() + 1, size, out);
    return true;
}

bool Si4463Device::transmit_packet(
    const uint8_t* frame,
    const size_t frame_size,
    const uint8_t preamble_bytes,
    const uint32_t timeout_us,
    Si4463TxTelemetry* const telemetry
) {
    if (telemetry != nullptr) {
        *telemetry = {};
        telemetry->call_start_us = prf::hal::time::now_us();
    }
    if (!begin_tx_session(preamble_bytes)) {
        return false;
    }
    const bool sent = transmit_packet_in_session(frame, frame_size, timeout_us, telemetry);
    end_tx_session();
    return sent;
}

bool Si4463Device::begin_tx_session(const uint8_t preamble_bytes) {
    if (!initialized_) {
        PRF_LOG_WARNING("si4463: begin_tx_session while not initialized");
        return false;
    }
    if (tx_session_active_) {
        return set_tx_session_preamble(preamble_bytes);
    }
    if (!set_tx_preamble(preamble_bytes)) {
        PRF_LOG_WARNING("si4463: begin_tx_session failed set_tx_preamble=%u", static_cast<unsigned>(preamble_bytes));
        return false;
    }
    if (!change_state(0x05)) {
        PRF_LOG_WARNING("si4463: begin_tx_session failed change_state(TX_TUNE)");
        return false;
    }
    if (!fifo_reset()) {
        PRF_LOG_WARNING("si4463: begin_tx_session failed fifo_reset");
        return false;
    }
    uint8_t ph = 0u;
    uint8_t modem = 0u;
    uint8_t chip = 0u;
    (void)read_interrupt_status(&ph, &modem, &chip);
    if (!set_tx_hop()) {
        PRF_LOG_WARNING("si4463: begin_tx_session failed set_tx_hop");
        return false;
    }
    tx_session_active_ = true;
    tx_session_preamble_bytes_ = preamble_bytes;
    return true;
}

bool Si4463Device::set_tx_session_preamble(const uint8_t preamble_bytes) {
    if (!initialized_ || !tx_session_active_) {
        PRF_LOG_WARNING(
            "si4463: set_tx_session_preamble invalid state init=%u active=%u",
            static_cast<unsigned>(initialized_ ? 1u : 0u),
            static_cast<unsigned>(tx_session_active_ ? 1u : 0u)
        );
        return false;
    }
    if (tx_session_preamble_bytes_ == preamble_bytes) {
        return true;
    }
    if (!set_tx_preamble(preamble_bytes)) {
        PRF_LOG_WARNING("si4463: set_tx_session_preamble failed preamble=%u", static_cast<unsigned>(preamble_bytes));
        return false;
    }
    tx_session_preamble_bytes_ = preamble_bytes;
    return true;
}

bool Si4463Device::transmit_packet_in_session(
    const uint8_t* const frame,
    const size_t frame_size,
    const uint32_t timeout_us,
    Si4463TxTelemetry* const telemetry
) {
    if (
        !initialized_ ||
        !tx_session_active_ ||
        frame == nullptr ||
        frame_size <= kSi4463OffsetSize ||
        frame_size > config_.max_field2_size
    ) {
        PRF_LOG_WARNING(
            "si4463: tx_in_session invalid args init=%u active=%u size=%lu max=%u",
            static_cast<unsigned>(initialized_ ? 1u : 0u),
            static_cast<unsigned>(tx_session_active_ ? 1u : 0u),
            static_cast<unsigned long>(frame_size),
            static_cast<unsigned>(config_.max_field2_size)
        );
        return false;
    }
    const size_t tx_fifo_size = frame_size + 1u;
    if (tx_fifo_size > (static_cast<size_t>(config_.max_field2_size) + 1u)) {
        return false;
    }

    std::array<uint8_t, 382> tx_fifo{};
    tx_fifo[0] = static_cast<uint8_t>(frame_size - kSi4463OffsetSize);
    std::copy_n(frame, frame_size, tx_fifo.data() + 1u);
    // SI4463 FIFO is smaller than maximum NPR field2 frame. For long packets we
    // must stream TX data in chunks while transmission is in progress.
    uint8_t rx_fifo_count = 0u;
    uint8_t tx_fifo_space = 0u;
    if (!read_fifo_counts(&rx_fifo_count, &tx_fifo_space, false)) {
        PRF_LOG_WARNING("si4463: tx_in_session failed read_fifo_counts");
        return false;
    }
    (void)rx_fifo_count;

    size_t tx_written = 0u;
    const size_t preload = std::min(static_cast<size_t>(tx_fifo_space), tx_fifo_size);
    if (preload == 0u) {
        PRF_LOG_WARNING(
            "si4463: tx_in_session preload zero tx_space=%u total=%lu",
            static_cast<unsigned>(tx_fifo_space),
            static_cast<unsigned long>(tx_fifo_size)
        );
        return false;
    }
    if (!write_tx_fifo(tx_fifo.data(), preload)) {
        PRF_LOG_WARNING("si4463: tx_in_session failed preload write bytes=%lu", static_cast<unsigned long>(preload));
        return false;
    }
    tx_written = preload;

    if (telemetry != nullptr) {
        telemetry->start_tx_cmd_us = prf::hal::time::now_us();
    }
    if (!start_tx(config_.tx_channel, static_cast<uint16_t>(tx_fifo_size))) {
        PRF_LOG_WARNING(
            "si4463: tx_in_session start_tx failed channel=%u size=%lu",
            static_cast<unsigned>(config_.tx_channel),
            static_cast<unsigned long>(tx_fifo_size)
        );
        return false;
    }

    const uint64_t start_us = prf::hal::time::now_us();
    bool sent = false;
    uint8_t ph = 0u;
    uint8_t modem = 0u;
    uint8_t chip = 0u;
    while ((prf::hal::time::now_us() - start_us) < timeout_us) {
        if (!read_interrupt_status(&ph, &modem, &chip)) {
            PRF_LOG_WARNING("si4463: tx_in_session read_interrupt_status failed");
            break;
        }
        if (tx_written < tx_fifo_size) {
            uint8_t rx_count_now = 0u;
            uint8_t tx_space_now = 0u;
            if (!read_fifo_counts(&rx_count_now, &tx_space_now, false)) {
                PRF_LOG_WARNING("si4463: tx_in_session stream read_fifo_counts failed");
                break;
            }
            (void)rx_count_now;
            const size_t remaining = tx_fifo_size - tx_written;
            const size_t chunk = std::min(static_cast<size_t>(tx_space_now), remaining);
            if (chunk > 0u) {
                if (!write_tx_fifo(tx_fifo.data() + tx_written, chunk)) {
                    PRF_LOG_WARNING("si4463: tx_in_session stream write failed bytes=%lu", static_cast<unsigned long>(chunk));
                    break;
                }
                tx_written += chunk;
            }
        }
        if ((ph & 0x20u) != 0u) {
            sent = (tx_written == tx_fifo_size);
            break;
        }
        prf::hal::time::sleep_us(100);
    }
    if (telemetry != nullptr) {
        telemetry->sent = sent;
        telemetry->tx_done_us = prf::hal::time::now_us();
    }
    if (!sent) {
        PRF_LOG_WARNING(
            "si4463: tx_in_session timeout ph=0x%02X modem=0x%02X chip=0x%02X written=%lu total=%lu",
            static_cast<unsigned>(ph),
            static_cast<unsigned>(modem),
            static_cast<unsigned>(chip),
            static_cast<unsigned long>(tx_written),
            static_cast<unsigned long>(tx_fifo_size)
        );
    }
    return sent;
}

void Si4463Device::end_tx_session() {
    if (!tx_session_active_) {
        return;
    }
    tx_session_active_ = false;
    tx_session_preamble_bytes_ = 0u;
    if (!switch_to_rx()) {
        PRF_LOG_WARNING("si4463: failed to switch back to RX");
    }
}

bool Si4463Device::read_interrupt_status(uint8_t* ph_pend, uint8_t* modem_pend, uint8_t* chip_pend) {
    uint8_t cmd[] = {kCmdGetIntStatus, 0x00, 0x00, 0x00};
    uint8_t rsp[8]{};
    if (!command(cmd, sizeof(cmd), rsp, sizeof(rsp), 2'000)) {
        return false;
    }
    if (ph_pend != nullptr) {
        *ph_pend = rsp[2];
    }
    if (modem_pend != nullptr) {
        *modem_pend = rsp[4];
    }
    if (chip_pend != nullptr) {
        *chip_pend = rsp[6];
    }
    return true;
}

bool Si4463Device::read_fast_response(uint8_t* frr4_out) {
    if (frr4_out == nullptr) {
        return false;
    }
    std::array<uint8_t, 5> tx{};
    std::array<uint8_t, 5> rx{};
    tx[0] = 0x50;  // FRR A read command
    hal_.cs_pin->set_low();
    const bool ok = hal_.spi_bus->transfer(tx.data(), rx.data(), tx.size());
    hal_.cs_pin->set_high();
    if (!ok) {
        return false;
    }
    prf::hal::time::sleep_us(1);
    frr4_out[0] = rx[1];
    frr4_out[1] = rx[2];
    frr4_out[2] = rx[3];
    frr4_out[3] = rx[4];
    return true;
}

bool Si4463Device::poll_irq_line_active() const {
    if (!is_valid_pin(hal_.nirq_pin)) {
        return false;
    }
    return !hal_.nirq_pin->read();
}

bool Si4463Device::rx_assembly_pending() const {
    return (rx_assembly_size_ > 0u) || (rx_expected_total_bytes_ > 0u);
}

bool Si4463Device::read_rx_packet(uint8_t* out, const size_t out_capacity, size_t* out_size) {
    if (out_size != nullptr) {
        *out_size = 0;
    }
    if (!initialized_ || out == nullptr || out_size == nullptr) {
        return false;
    }
    if (!drain_rx_fifo_to_assembly()) {
        return false;
    }
    return extract_assembled_packet(out, out_capacity, out_size);
}

bool Si4463Device::read_fifo_counts(
    uint8_t* const rx_fifo_count,
    uint8_t* const tx_fifo_space,
    const bool reset
) {
    if (rx_fifo_count == nullptr || tx_fifo_space == nullptr) {
        return false;
    }
    const uint8_t cmd[] = {kCmdFifoInfo, static_cast<uint8_t>(reset ? 0x03u : 0x00u)};
    uint8_t rsp[2]{};
    if (!command(cmd, sizeof(cmd), rsp, sizeof(rsp), 2'000)) {
        return false;
    }
    *rx_fifo_count = rsp[0];
    *tx_fifo_space = rsp[1];
    return true;
}

void Si4463Device::reset_rx_assembly() {
    rx_assembly_size_ = 0u;
    rx_expected_total_bytes_ = 0u;
}

bool Si4463Device::drain_rx_fifo_to_assembly() {
    uint8_t rx_fifo_count = 0u;
    uint8_t tx_fifo_space = 0u;
    if (!read_fifo_counts(&rx_fifo_count, &tx_fifo_space, false)) {
        return false;
    }
    (void)tx_fifo_space;
    if (rx_fifo_count == 0u) {
        return true;
    }

    const size_t count = static_cast<size_t>(rx_fifo_count);
    if ((rx_assembly_size_ + count) > rx_assembly_.size()) {
        if (rx_assembly_overflow_streak_ < 0xFFu) {
            ++rx_assembly_overflow_streak_;
        }
        PRF_LOG_WARNING(
            "si4463: rx assembly overflow (have=%lu add=%lu streak=%u), resetting",
            static_cast<unsigned long>(rx_assembly_size_),
            static_cast<unsigned long>(count),
            static_cast<unsigned>(rx_assembly_overflow_streak_)
        );
        // Drop corrupted/partial assembly immediately to avoid overflow loops.
        reset_rx_assembly();
        (void)fifo_reset();
        if (rx_assembly_overflow_streak_ >= kRxAssemblyOverflowStreakLimit) {
            initialized_ = false;
            PRF_LOG_ERROR(
                "si4463: rx assembly overflow streak reached %u, marking radio unhealthy",
                static_cast<unsigned>(rx_assembly_overflow_streak_)
            );
        }
        return false;
    }
    if (!read_rx_fifo(rx_assembly_.data() + rx_assembly_size_, count)) {
        return false;
    }
    rx_assembly_overflow_streak_ = 0u;
    rx_assembly_size_ += count;
    return true;
}

bool Si4463Device::extract_assembled_packet(
    uint8_t* const out,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (out_size != nullptr) {
        *out_size = 0;
    }
    if (out == nullptr || out_size == nullptr) {
        return false;
    }

    if (rx_expected_total_bytes_ == 0u) {
        if (rx_assembly_size_ < 1u) {
            return false;
        }
        size_t packet_size = static_cast<size_t>(rx_assembly_[0]) + kSi4463OffsetSize;
        packet_size = std::min(packet_size, static_cast<size_t>(config_.max_field2_size));
        if (packet_size == 0u) {
            reset_rx_assembly();
            return false;
        }
        rx_expected_total_bytes_ = packet_size + 1u;  // includes raw length byte
    }

    if (rx_assembly_size_ < rx_expected_total_bytes_) {
        return false;
    }

    const size_t packet_size = rx_expected_total_bytes_ - 1u;
    if (packet_size > out_capacity) {
        PRF_LOG_WARNING(
            "si4463: assembled packet too large=%lu (cap=%lu), dropping",
            static_cast<unsigned long>(packet_size),
            static_cast<unsigned long>(out_capacity)
        );
    } else {
        std::memcpy(out, rx_assembly_.data() + 1u, packet_size);
        *out_size = packet_size;
    }

    const size_t remaining = rx_assembly_size_ - rx_expected_total_bytes_;
    if (remaining > 0u) {
        std::memmove(rx_assembly_.data(), rx_assembly_.data() + rx_expected_total_bytes_, remaining);
    }
    rx_assembly_size_ = remaining;
    rx_expected_total_bytes_ = 0u;
    return (*out_size > 0u);
}

bool Si4463Device::healthy() const {
    return initialized_;
}

}  // namespace npr::rf
