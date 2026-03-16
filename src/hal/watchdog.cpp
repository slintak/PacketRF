#include "hal/watchdog.hpp"

#include "hal/platform.hpp"
#include "hardware/watchdog.h"

namespace prf::hal::watchdog {

namespace {

constexpr uint32_t kDiagnosticMarkerMagic = 0x50524657u;  // "PRFW"

}

bool caused_reboot() {
    return watchdog_caused_reboot();
}

void enable(const uint32_t timeout_ms, const bool pause_on_debug) {
    if (!watchdog_caused_reboot()) {
        clear_diagnostic_marker();
    }
    watchdog_enable(timeout_ms, pause_on_debug);
}

void update() {
    watchdog_update();
}

void set_diagnostic_marker(const uint32_t marker) {
    watchdog_hw->scratch[0] = kDiagnosticMarkerMagic;
    watchdog_hw->scratch[1] = marker;
}

uint32_t diagnostic_marker() {
    if (watchdog_hw->scratch[0] != kDiagnosticMarkerMagic) {
        return 0u;
    }
    return watchdog_hw->scratch[1];
}

void clear_diagnostic_marker() {
    watchdog_hw->scratch[0] = 0u;
    watchdog_hw->scratch[1] = 0u;
}

[[noreturn]] void reboot_now() {
    clear_diagnostic_marker();
    watchdog_reboot(0u, 0u, 0u);
    watchdog_enable(1u, true);
    prf::hal::platform::halt_forever();
}

}  // namespace prf::hal::watchdog
