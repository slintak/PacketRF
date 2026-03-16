#include "hal/gpio_pin.hpp"

#include "hardware/gpio.h"

namespace {

bool is_valid_pin(const uint32_t pin) {
    return pin < static_cast<uint32_t>(NUM_BANK0_GPIOS);
}

}  // namespace

namespace prf::hal {

void GpioPin::bind(const uint32_t pin) {
    pin_ = pin;
}

bool GpioPin::valid() const {
    return is_valid_pin(pin_);
}

uint32_t GpioPin::number() const {
    return pin_;
}

bool GpioPin::configure_input(const Pull pull) const {
    if (!valid()) {
        return false;
    }
    gpio_init(pin_);
    gpio_set_dir(pin_, GPIO_IN);
    switch (pull) {
        case Pull::Up:
            gpio_pull_up(pin_);
            break;
        case Pull::Down:
            gpio_pull_down(pin_);
            break;
        case Pull::None:
            gpio_disable_pulls(pin_);
            break;
    }
    return true;
}

bool GpioPin::configure_output(const bool initial_high) const {
    if (!valid()) {
        return false;
    }
    gpio_init(pin_);
    gpio_set_dir(pin_, GPIO_OUT);
    gpio_put(pin_, initial_high ? 1 : 0);
    return true;
}

bool GpioPin::set_function(const Function function) const {
    if (!valid()) {
        return false;
    }
    gpio_function_t gpio_function = GPIO_FUNC_SIO;
    switch (function) {
        case Function::Sio:
            gpio_function = GPIO_FUNC_SIO;
            break;
        case Function::Spi:
            gpio_function = GPIO_FUNC_SPI;
            break;
    }
    gpio_set_function(pin_, gpio_function);
    return true;
}

void GpioPin::write(const bool high) const {
    if (!valid()) {
        return;
    }
    gpio_put(pin_, high ? 1 : 0);
}

void GpioPin::set_high() const {
    write(true);
}

void GpioPin::set_low() const {
    write(false);
}

void GpioPin::toggle() const {
    if (!valid()) {
        return;
    }
    gpio_xor_mask(1u << pin_);
}

bool GpioPin::read() const {
    if (!valid()) {
        return false;
    }
    return gpio_get(pin_) != 0;
}

}  // namespace prf::hal
