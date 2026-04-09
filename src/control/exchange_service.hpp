#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "cbor/cbor.hpp"
#include "control/control_services.hpp"
#include "control/errors.hpp"
#include "control/dispatcher.hpp"
#include "control/limits.hpp"
#include "control/registry.hpp"

namespace prf::crypto {
class IKeyService;
class IBootstrapService;
}

/// Transport-neutral control exchange orchestration and shared request/response types.
namespace prf::control {

/// Policy controlling whether successful responses should be COSE-signed.
enum class ResponseSigningPolicy : uint8_t {
    /// Never sign response payloads.
    Never = 0,
    /// Sign when input/request context allows signing without overflow.
    WhenPossible = 1,
    /// Require signature, otherwise fail with control error.
    Required = 2,
};

/// One inbound transport-neutral management request.
struct ExchangeRequest final {
    /// Raw request payload bytes (CBOR or COSE-wrapped CBOR).
    std::span<const uint8_t> payload{};
    /// Transport-level content-format presence flag.
    bool has_content_format = false;
    /// Transport-level content-format value.
    uint16_t content_format = 0u;
};

/// One outbound transport-neutral management response.
struct ExchangeResponse final {
    /// Borrowed view into caller-provided TX buffer.
    std::span<const uint8_t> payload{};
    bool has_content_format = false;
    uint16_t content_format = 0u;
    /// True for successful business response.
    bool ok = false;
    /// True when transport should use "changed/content" success code.
    bool use_changed_code = false;
    /// Stable string token from `to_string(ErrorCode)` on logical failure.
    const char* error_code = nullptr;
    /// Internal logical error enum for transport/status mapping.
    ErrorCode error = ErrorCode::ServiceUnavailable;
};

/// Caller-owned buffers used by exchange for decode/sign/encode work.
struct ExchangeBuffers final {
    /// Scratch used by decode/verify helpers.
    std::span<uint8_t> rx_scratch{};
    /// Target buffer where final response payload is assembled.
    std::span<uint8_t> tx_buffer{};
};

/// Transport-agnostic control exchange orchestrator.
///
/// This class is reentrant with caller-owned buffers. Single-flight is enforced
/// by `ExchangeGuard` in `dispatch()`.
class ExchangeService final {
public:
    /// Constructs service with mandatory shared dependencies.
    ExchangeService(IClock& clock, const IDeviceIdentity& device_identity);

    /// Sets active command descriptor table view.
    void set_commands(std::span<const CommandDescriptor> commands);
    /// Injects provider used by `/system/status`.
    void set_system_status_source(const ISystemStatusSource* system_status_source);
    /// Injects controller used by `/system/reboot`.
    void set_reboot_controller(ISystemRebootController* reboot_controller);
    /// Injects rotating nonce source used for signed-write freshness.
    void set_nonce_source(const IManagementNonceSource* nonce_source);
    /// Injects key service used for COSE verify/sign.
    void set_key_service(prf::crypto::IKeyService* key_service);
    /// Injects bootstrap-mode state used by bootstrap install authentication.
    void set_bootstrap_service(const prf::crypto::IBootstrapService* bootstrap_service);
    /// Sets response signing policy.
    void set_response_signing_policy(ResponseSigningPolicy policy);

    /// Processes one request and writes one response into caller buffers.
    ///
    /// Returns false only on irrecoverable transport-level failure (for example
    /// null output pointer or invalid buffer contract). Logical/business errors
    /// are returned in `out_response` with `ok=false` and `error_code`.
    bool dispatch(const ExchangeRequest& request, const ExchangeBuffers& buffers, ExchangeResponse* out_response);

private:
    ControlServices services_{};
    CommandRegistry registry_;
    Dispatcher dispatcher_;
    prf::crypto::IKeyService* key_service_ = nullptr;
    const prf::crypto::IBootstrapService* bootstrap_service_ = nullptr;
    ResponseSigningPolicy response_signing_policy_ = ResponseSigningPolicy::Never;
};

}  // namespace prf::control
