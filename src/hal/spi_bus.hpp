#pragma once

#include <cstddef>
#include <cstdint>

namespace prf::hal {

class GpioPin;

class SpiBus final {
public:
    static void* controller0();
    static void* controller1();

    struct Config final {
        void* controller = nullptr;
        uint32_t baudrate_hz = 10'000'000u;
        GpioPin* sck_pin = nullptr;
        GpioPin* mosi_pin = nullptr;
        GpioPin* miso_pin = nullptr;
    };

    bool init(const Config& config);
    bool ready() const;
    const char* label() const;

    bool write(const uint8_t* tx, size_t size) const;
    bool transfer(const uint8_t* tx, uint8_t* rx, size_t size) const;

private:
    void* controller_ = nullptr;
    bool initialized_ = false;
};

}  // namespace prf::hal
