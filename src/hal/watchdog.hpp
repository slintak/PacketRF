#pragma once

#include <cstdint>

namespace prf::hal::watchdog {

bool caused_reboot();
void enable(uint32_t timeout_ms, bool pause_on_debug);
void update();
void set_diagnostic_marker(uint32_t marker);
uint32_t diagnostic_marker();
void clear_diagnostic_marker();
[[noreturn]] void reboot_now();

}  // namespace prf::hal::watchdog
