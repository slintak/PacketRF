#pragma once

#include <cstdint>

namespace prf::hal {

class GpioPin final {
public:
    enum class Direction : uint8_t {
        Input = 0,
        Output = 1,
    };

    enum class Pull : uint8_t {
        None = 0,
        Up = 1,
        Down = 2,
    };

    enum class Function : uint8_t {
        Sio = 0,
        Spi = 1,
    };

    static constexpr uint32_t kInvalidPin = 0xFFFFFFFFu;

    constexpr explicit GpioPin(const uint32_t pin = kInvalidPin) : pin_(pin) {}

    void bind(uint32_t pin);
    bool valid() const;
    uint32_t number() const;

    bool configure_input(Pull pull = Pull::None) const;
    bool configure_output(bool initial_high) const;
    bool set_function(Function function) const;

    void write(bool high) const;
    void set_high() const;
    void set_low() const;
    void toggle() const;
    bool read() const;

private:
    uint32_t pin_ = kInvalidPin;
};

}  // namespace prf::hal
