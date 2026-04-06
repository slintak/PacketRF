#pragma once

#include <cstdint>

namespace prf::serial {

/// Abstract byte-stream backend used by the serial control transport.
///
/// Implementations typically wrap USB CDC or UART-style drivers and provide the
/// minimal operations needed by `ControlService`.
class IStreamIo {
public:
    virtual ~IStreamIo() = default;
    /// Initializes the underlying stream backend.
    virtual bool init() = 0;
    /// Services backend-specific polling or housekeeping.
    virtual void service() = 0;
    /// Returns number of readable bytes currently available.
    virtual uint32_t available() = 0;
    /// Reads up to `length` bytes into caller-provided buffer.
    virtual uint32_t read(void* buffer, uint32_t length) = 0;
    /// Writes up to `length` bytes with backend-defined timeout behavior.
    virtual uint32_t write(const void* buffer, uint32_t length, uint32_t timeout_ms) = 0;
    /// Returns short backend label used in diagnostics.
    virtual const char* label() const = 0;
};

}  // namespace prf::serial
