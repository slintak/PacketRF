#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>

#include "control/response_writer.hpp"

/// Shared control service contracts injected into generic command handlers.
namespace prf::control {

class CommandRegistry;

/// Named system telemetry views exposed through `/system/*`.
enum class SystemView : uint8_t {
    Status,
    Tasks,
    Memory,
};

/// Abstract clock source used by shared control commands.
class IClock {
public:
    virtual ~IClock() = default;
    /// Returns current UNIX time in whole seconds.
    virtual uint64_t unix_time_seconds() const = 0;
};

/// Abstract device identity provider used by diagnostics endpoints.
class IDeviceIdentity {
public:
    virtual ~IDeviceIdentity() = default;
    /// Reads stable 8-byte unique identifier.
    virtual bool read_unique_id_8(std::array<uint8_t, 8>* out_id) const = 0;
};

/// Abstract source for `/system/*` payload fields.
class ISystemStatusSource {
public:
    virtual ~ISystemStatusSource() = default;
    /// Returns number of key/value pairs emitted by `append_system_view`.
    virtual size_t system_view_field_count(SystemView view) const = 0;
    /// Appends one system telemetry view into caller-owned response writer.
    ///
    /// Implementations should fail fast when `out` reports overflow/error.
    virtual bool append_system_view(SystemView view, ResponseWriter* out) const = 0;
};

/// Abstract reboot controller used by `/system/reboot`.
class ISystemRebootController {
public:
    virtual ~ISystemRebootController() = default;
    /// Schedules reboot request; returns false when reboot cannot be scheduled.
    virtual bool request_reboot() = 0;
};

/// Snapshot of current management nonce state.
struct NonceSnapshot final {
    std::array<uint8_t, 12> nonce{};
    std::array<uint8_t, 8> boot_id{};
    uint32_t valid_for_s = 0u;
    uint32_t rotation_period_s = 0u;
};

/// Rotating nonce source used for signed-write freshness.
class IManagementNonceSource {
public:
    virtual ~IManagementNonceSource() = default;
    /// Returns current nonce snapshot.
    virtual bool snapshot(NonceSnapshot* out_snapshot) const = 0;
    /// Returns true when provided nonce matches currently active nonce.
    virtual bool matches_current(std::span<const uint8_t> nonce) const = 0;
};

/// Narrow dependency bundle passed into command handlers.
///
/// All pointers are non-owning and must outlive command dispatch.
struct ControlServices final {
    IClock* clock = nullptr;
    const IDeviceIdentity* device_identity = nullptr;
    const ISystemStatusSource* system_status_source = nullptr;
    ISystemRebootController* reboot_controller = nullptr;
    const IManagementNonceSource* nonce_source = nullptr;
    const CommandRegistry* command_registry = nullptr;
};

}  // namespace prf::control
