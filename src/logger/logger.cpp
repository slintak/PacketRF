#include "logger.hpp"

#include <cstdarg>
#include <cstdio>

#include "hal/time.hpp"
#if LOG_USB_CDC_ENABLED
#include "hal/usb/cdc_io.hpp"
#endif

#ifndef LOG_LEVEL_VALUE
#define LOG_LEVEL_VALUE 1
#endif

#ifndef LOG_STDIO_ENABLED
#define LOG_STDIO_ENABLED 1
#endif

#ifndef LOG_USB_CDC_ENABLED
#define LOG_USB_CDC_ENABLED 0
#endif

#ifndef LOG_USB_CDC_INTERFACE
#define LOG_USB_CDC_INTERFACE 0
#endif

#ifndef NET_ENABLE_PPPOS
#define NET_ENABLE_PPPOS 0
#endif

namespace prf::log {
namespace {

constexpr uint32_t kUsbCdcWriteTimeoutMs = (NET_ENABLE_PPPOS != 0) ? 5u : 100u;

const char* level_name(Level level) {
    switch (level) {
        case Level::Debug:
            return "DEBUG";
        case Level::Info:
            return "INFO";
        case Level::Warning:
            return "WARNING";
        case Level::Error:
            return "ERROR";
        default:
            return "UNKNOWN";
    }
}

void write_v(Level level, const char* fmt, va_list args) {
#if (LOG_STDIO_ENABLED == 0) && (LOG_USB_CDC_ENABLED == 0)
    (void)level;
    (void)fmt;
    (void)args;
    return;
#endif

    char message[256];
    vsnprintf(message, sizeof(message), fmt, args);

    const uint32_t ms_since_boot = prf::hal::time::now_ms();
    char line[320];
    const int line_len = snprintf(
        line,
        sizeof(line),
        "[%10lu ms] [%s] %s\n",
        static_cast<unsigned long>(ms_since_boot),
        level_name(level),
        message
    );
    if (line_len <= 0) {
        return;
    }

#if LOG_USB_CDC_ENABLED
    bool usb_delivered = false;
    if (prf::usb::cdc::init()) {
        // Avoid blocking write retries while host is not connected yet.
        if (prf::usb::cdc::connected(LOG_USB_CDC_INTERFACE)) {
            const uint32_t to_send = static_cast<uint32_t>(
                (line_len < static_cast<int>(sizeof(line))) ? line_len : (sizeof(line) - 1)
            );
            const uint32_t sent = prf::usb::cdc::write(LOG_USB_CDC_INTERFACE, line, to_send, kUsbCdcWriteTimeoutMs);
            usb_delivered = (sent == to_send);
        }
    }
#if !LOG_STDIO_ENABLED
    (void)usb_delivered;
#endif
#endif
#if LOG_STDIO_ENABLED
    #if LOG_USB_CDC_ENABLED
    if (!usb_delivered)
    #endif
    {
        printf("%s", line);
        fflush(stdout);
    }
#endif
}

}  // namespace

void write(Level level, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    write_v(level, fmt, args);
    va_end(args);
}

#define PRF_DEFINE_LOG_WRAPPER(name, level_enum) \
    void name(const char* fmt, ...) { \
        va_list args; \
        va_start(args, fmt); \
        write_v(level_enum, fmt, args); \
        va_end(args); \
    }

PRF_DEFINE_LOG_WRAPPER(debug, Level::Debug)
PRF_DEFINE_LOG_WRAPPER(info, Level::Info)
PRF_DEFINE_LOG_WRAPPER(warning, Level::Warning)
PRF_DEFINE_LOG_WRAPPER(error, Level::Error)

#undef PRF_DEFINE_LOG_WRAPPER

}  // namespace prf::log
