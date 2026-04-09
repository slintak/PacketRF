#pragma once

#include <cstdint>

namespace prf::control {

/// Logical control-layer error codes encoded into management responses.
enum class ErrorCode : uint64_t {
    /// Request cannot be decoded or violates command argument contract.
    InvalidRequest = 1001u,
    /// Request is authenticated but does not satisfy command authorization policy.
    Unauthorized = 1002u,
    /// Device is in bootstrap mode and normal owned-runtime command is unavailable.
    BootstrapRequired = 1101u,
    /// Bootstrap code did not match current device bootstrap code.
    InvalidBootstrapCode = 1102u,
    /// Bootstrap install is no longer allowed because device is already owned.
    BootstrapAlreadyCompleted = 1103u,
    /// Bootstrap request requested invalid key flags.
    BootstrapKeyFlagsInvalid = 1104u,
    /// Bootstrap request metadata or signature contract is invalid.
    InvalidBootstrapRequest = 1105u,
    /// Signed write request is missing required nonce metadata.
    NonceRequired = 1201u,
    /// Signed request carried malformed nonce metadata.
    NonceInvalid = 1202u,
    /// Signed write request used a stale device nonce.
    NonceStale = 1203u,
    /// Requested command path does not exist in current registry.
    NotFound = 1404u,
    /// Another request is currently in-flight and exchange guard rejected this one.
    Busy = 1429u,
    /// Dependency/service is unavailable or reply budget was exceeded.
    ServiceUnavailable = 1503u,
};

/// Converts ErrorCode to stable wire-visible string token.
const char* to_string(ErrorCode code);

}  // namespace prf::control
