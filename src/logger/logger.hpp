#pragma once

/// PacketRF logging namespace.
///
/// This namespace provides the low-level logging sink used by the firmware.
/// Normal application and module code should prefer the `PRF_LOG_*` macros
/// defined below, because those macros apply compile-time log-level gating at
/// the call site.
namespace prf::log {

/// Runtime log severity.
enum class Level {
    Debug = 0,
    Info = 1,
    Warning = 2,
    Error = 3,
};

/// Writes one formatted log line using an explicitly selected severity.
///
/// This is the lowest-level public logging entry point. Most firmware code
/// should use the `PRF_LOG_*` macros instead so disabled log levels disappear
/// completely from the compiled call site.
void write(Level level, const char* fmt, ...);
/// Writes one debug log line.
///
/// Prefer `PRF_LOG_DEBUG(...)` in normal code.
void debug(const char* fmt, ...);
/// Writes one informational log line.
///
/// Prefer `PRF_LOG_INFO(...)` in normal code.
void info(const char* fmt, ...);
/// Writes one warning log line.
///
/// Prefer `PRF_LOG_WARNING(...)` in normal code.
void warning(const char* fmt, ...);
/// Writes one error log line.
///
/// Prefer `PRF_LOG_ERROR(...)` in normal code.
void error(const char* fmt, ...);

}  // namespace prf::log

#ifndef LOG_LEVEL_VALUE
#define LOG_LEVEL_VALUE 1
#endif

#define PRF_LOG_LEVEL_DEBUG 0
#define PRF_LOG_LEVEL_INFO 1
#define PRF_LOG_LEVEL_WARNING 2
#define PRF_LOG_LEVEL_ERROR 3

#if LOG_LEVEL_VALUE <= PRF_LOG_LEVEL_DEBUG
#define PRF_LOG_DEBUG_ENABLED 1
#else
#define PRF_LOG_DEBUG_ENABLED 0
#endif

#if LOG_LEVEL_VALUE <= PRF_LOG_LEVEL_INFO
#define PRF_LOG_INFO_ENABLED 1
#else
#define PRF_LOG_INFO_ENABLED 0
#endif

#if LOG_LEVEL_VALUE <= PRF_LOG_LEVEL_WARNING
#define PRF_LOG_WARNING_ENABLED 1
#else
#define PRF_LOG_WARNING_ENABLED 0
#endif

#if LOG_LEVEL_VALUE <= PRF_LOG_LEVEL_ERROR
#define PRF_LOG_ERROR_ENABLED 1
#else
#define PRF_LOG_ERROR_ENABLED 0
#endif

/// Expands to a debug log call when `LOG_LEVEL` is `DEBUG`.
///
/// When debug logging is disabled this macro expands to `((void)0)`, so the
/// call site, format string, and argument evaluation disappear at compile time.
#if PRF_LOG_DEBUG_ENABLED
#define PRF_LOG_DEBUG(...) ::prf::log::debug(__VA_ARGS__)
#else
#define PRF_LOG_DEBUG(...) ((void)0)
#endif

/// Expands to an informational log call when `LOG_LEVEL` is `DEBUG` or `INFO`.
///
/// When info logging is disabled this macro expands to `((void)0)`, so the
/// call site, format string, and argument evaluation disappear at compile time.
#if PRF_LOG_INFO_ENABLED
#define PRF_LOG_INFO(...) ::prf::log::info(__VA_ARGS__)
#else
#define PRF_LOG_INFO(...) ((void)0)
#endif

/// Expands to a warning log call when `LOG_LEVEL` allows warnings.
///
/// Warning logs remain available in `WARNING` and more verbose builds. When
/// warnings are disabled this macro expands to `((void)0)`.
#if PRF_LOG_WARNING_ENABLED
#define PRF_LOG_WARNING(...) ::prf::log::warning(__VA_ARGS__)
#else
#define PRF_LOG_WARNING(...) ((void)0)
#endif

/// Expands to an error log call when `LOG_LEVEL` allows errors.
///
/// Error logs remain available in `ERROR` and more verbose builds. When errors
/// are disabled this macro expands to `((void)0)`.
#if PRF_LOG_ERROR_ENABLED
#define PRF_LOG_ERROR(...) ::prf::log::error(__VA_ARGS__)
#else
#define PRF_LOG_ERROR(...) ((void)0)
#endif
