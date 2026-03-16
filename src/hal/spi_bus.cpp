#include "hal/spi_bus.hpp"

#include "hal/gpio_pin.hpp"
#include "hardware/spi.h"

namespace {

spi_inst_t* as_spi_instance(void* controller) {
    return static_cast<spi_inst_t*>(controller);
}

}  // namespace

namespace prf::hal {

void* SpiBus::controller0() {
    return spi0;
}

void* SpiBus::controller1() {
    return spi1;
}

bool SpiBus::init(const Config& config) {
    initialized_ = false;
    controller_ = nullptr;

    if (config.controller == nullptr || config.sck_pin == nullptr || config.mosi_pin == nullptr || config.miso_pin == nullptr) {
        return false;
    }
    if (!config.sck_pin->valid() || !config.mosi_pin->valid() || !config.miso_pin->valid()) {
        return false;
    }

    spi_inst_t* spi = as_spi_instance(config.controller);
    if (spi == nullptr) {
        return false;
    }

    spi_init(spi, config.baudrate_hz);
    spi_set_format(spi, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);

    if (!config.sck_pin->set_function(GpioPin::Function::Spi)) {
        return false;
    }
    if (!config.mosi_pin->set_function(GpioPin::Function::Spi)) {
        return false;
    }
    if (!config.miso_pin->set_function(GpioPin::Function::Spi)) {
        return false;
    }

    controller_ = config.controller;
    initialized_ = true;
    return true;
}

bool SpiBus::ready() const {
    return initialized_ && (controller_ != nullptr);
}

const char* SpiBus::label() const {
    if (!ready()) {
        return "none";
    }
    spi_inst_t* spi = as_spi_instance(controller_);
    if (spi == spi0) {
        return "spi0";
    }
    if (spi == spi1) {
        return "spi1";
    }
    return "spi?";
}

bool SpiBus::write(const uint8_t* tx, const size_t size) const {
    if (!ready() || tx == nullptr || size == 0u) {
        return false;
    }
    spi_inst_t* spi = as_spi_instance(controller_);
    const int written = spi_write_blocking(spi, tx, size);
    return written == static_cast<int>(size);
}

bool SpiBus::transfer(const uint8_t* tx, uint8_t* rx, const size_t size) const {
    if (!ready() || tx == nullptr || rx == nullptr || size == 0u) {
        return false;
    }
    spi_inst_t* spi = as_spi_instance(controller_);
    const int moved = spi_write_read_blocking(spi, tx, rx, size);
    return moved == static_cast<int>(size);
}

}  // namespace prf::hal
