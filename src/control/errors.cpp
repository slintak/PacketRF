#include "control/errors.hpp"

namespace prf::control {

const char* to_string(const ErrorCode code) {
    switch (code) {
        case ErrorCode::InvalidRequest:
            return "invalid_request";
        case ErrorCode::Unauthorized:
            return "unauthorized";
        case ErrorCode::BootstrapRequired:
            return "bootstrap_required";
        case ErrorCode::InvalidBootstrapCode:
            return "invalid_bootstrap_code";
        case ErrorCode::BootstrapAlreadyCompleted:
            return "bootstrap_already_completed";
        case ErrorCode::BootstrapKeyFlagsInvalid:
            return "bootstrap_key_flags_invalid";
        case ErrorCode::InvalidBootstrapRequest:
            return "invalid_bootstrap_request";
        case ErrorCode::NonceRequired:
            return "nonce_required";
        case ErrorCode::NonceInvalid:
            return "nonce_invalid";
        case ErrorCode::NonceStale:
            return "nonce_stale";
        case ErrorCode::NotFound:
            return "not_found";
        case ErrorCode::Busy:
            return "busy";
        case ErrorCode::ServiceUnavailable:
            return "service_unavailable";
        default:
            return "error";
    }
}

}  // namespace prf::control
