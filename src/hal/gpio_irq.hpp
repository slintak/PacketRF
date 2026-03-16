#pragma once

#include <cstddef>
#include <cstdint>

#include "hal/gpio_pin.hpp"

namespace prf::hal {

/**
 * Pico GPIO IRQ binding helper.
 *
 * This helper centralizes MCU-specific callback registration so higher layers
 * can request edge notifications without including Pico GPIO headers or
 * owning global callback state directly.
 *
 * Contract:
 * - multiple bindings may coexist globally on different GPIO pins,
 * - one binding instance owns exactly one GPIO pin at a time,
 * - shared ownership of one GPIO pin by multiple bindings is not supported,
 * - disabling one binding turns the MCU IRQ source off for that GPIO pin.
 *
 * Callers must therefore ensure that one physical GPIO pin is managed by only
 * one \ref GpioIrqBinding at a time.
 */
class GpioIrqBinding final {
public:
    using Callback = void (*)(uint32_t gpio, uint32_t events, void* user_ctx);

    enum class Event : uint32_t {
        LevelLow = 0x1u,
        LevelHigh = 0x2u,
        EdgeFall = 0x4u,
        EdgeRise = 0x8u,
    };

    GpioIrqBinding() = default;
    ~GpioIrqBinding();

    GpioIrqBinding(const GpioIrqBinding&) = delete;
    GpioIrqBinding& operator=(const GpioIrqBinding&) = delete;

    /// Binds edge callback for one GPIO pin.
    ///
    /// Returns false when the pin/callback is invalid or when the global
    /// binding table has no free slot.
    bool enable(const GpioPin& pin, uint32_t events, Callback callback, void* user_ctx);

    /// Disables previously enabled GPIO IRQ binding.
    void disable();

    bool enabled() const { return enabled_; }
    uint32_t pin_number() const { return pin_number_; }

private:
    static void gpio_irq_callback(unsigned int gpio, uint32_t events);
    static constexpr size_t kMaxBindings = 8u;
    static int find_owner_slot(const GpioIrqBinding* owner);
    static int find_free_slot();

    Callback callback_ = nullptr;
    void* user_ctx_ = nullptr;
    uint32_t pin_number_ = GpioPin::kInvalidPin;
    bool enabled_ = false;

    static GpioIrqBinding* owners_[kMaxBindings];
};

}  // namespace prf::hal
