#include "hal/platform.hpp"

#include "pico/stdlib.h"
#include "pico/stdio.h"

#if !FW_STDIO_USB_ENABLED
#include "pico/stdio_usb.h"
#endif

namespace prf::hal::platform {

void init_stdio() {
    stdio_init_all();
#if !FW_STDIO_USB_ENABLED
    // Keep the USB device stack running for CDC/NCM, but detach it from printf
    // so logs stay on UART while the CDC ACM port remains available for control.
    stdio_set_driver_enabled(&stdio_usb, false);
#endif
}

void idle() {
    tight_loop_contents();
}

[[noreturn]] void halt_forever() {
    for (;;) {
        idle();
    }
}

}  // namespace prf::hal::platform
