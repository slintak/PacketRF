#include "hal/gpio_irq.hpp"

#include "hardware/gpio.h"

namespace prf::hal {

GpioIrqBinding* GpioIrqBinding::owners_[GpioIrqBinding::kMaxBindings] = {};

GpioIrqBinding::~GpioIrqBinding() {
    disable();
}

bool GpioIrqBinding::enable(
    const GpioPin& pin,
    const uint32_t events,
    const Callback callback,
    void* const user_ctx
) {
    if (!pin.valid() || callback == nullptr) {
        return false;
    }

    const uint32_t pin_number = pin.number();
    if (enabled_ && pin_number_ == pin_number && callback_ == callback && user_ctx_ == user_ctx) {
        return true;
    }

    disable();
    const int free_slot = find_free_slot();
    if (free_slot < 0) {
        return false;
    }
    owners_[free_slot] = this;
    gpio_set_irq_enabled_with_callback(pin_number, events, true, &GpioIrqBinding::gpio_irq_callback);
    callback_ = callback;
    user_ctx_ = user_ctx;
    pin_number_ = pin_number;
    enabled_ = true;
    return true;
}

void GpioIrqBinding::disable() {
    if (!enabled_) {
        return;
    }
    if (pin_number_ != GpioPin::kInvalidPin) {
        gpio_set_irq_enabled(pin_number_, GPIO_IRQ_EDGE_FALL, false);
        gpio_set_irq_enabled(pin_number_, GPIO_IRQ_EDGE_RISE, false);
    }
    const int slot = find_owner_slot(this);
    if (slot >= 0) {
        owners_[slot] = nullptr;
    }
    callback_ = nullptr;
    user_ctx_ = nullptr;
    pin_number_ = GpioPin::kInvalidPin;
    enabled_ = false;
}

void GpioIrqBinding::gpio_irq_callback(const unsigned int gpio, const uint32_t events) {
    for (auto* const owner : owners_) {
        if (owner == nullptr || !owner->enabled_ || owner->callback_ == nullptr) {
            continue;
        }
        if (owner->pin_number_ != static_cast<uint32_t>(gpio)) {
            continue;
        }
        owner->callback_(static_cast<uint32_t>(gpio), events, owner->user_ctx_);
    }
}

int GpioIrqBinding::find_owner_slot(const GpioIrqBinding* const owner) {
    for (size_t i = 0; i < kMaxBindings; ++i) {
        if (owners_[i] == owner) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int GpioIrqBinding::find_free_slot() {
    for (size_t i = 0; i < kMaxBindings; ++i) {
        if (owners_[i] == nullptr) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

}  // namespace prf::hal
