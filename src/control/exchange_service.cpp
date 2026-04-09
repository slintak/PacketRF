#include "control/exchange_service.hpp"

#include <array>
#include <utility>

#include "control/errors.hpp"
#include "control/exchange_guard.hpp"
#include "control/protocol/message_decoder.hpp"
#include "control/response_writer.hpp"
#include "cose/cose.hpp"
#include "crypto/control_commands.hpp"
#include "crypto/ed25519.hpp"
#include "crypto/key_service.hpp"

namespace prf::control {
namespace {

bool fill_exchange_response(
    const ResponseWriter& writer,
    const bool logical_ok,
    const ErrorCode logical_error,
    const char* const logical_error_code,
    ExchangeResponse* const out_response
) {
    if (out_response == nullptr) {
        return false;
    }
    const std::span<const uint8_t> payload = writer.payload();
    if (payload.empty()) {
        return false;
    }
    out_response->payload = payload;
    out_response->has_content_format = true;
    out_response->content_format = 60u;
    out_response->ok = logical_ok;
    out_response->error = logical_error;
    out_response->error_code = logical_error_code;
    return true;
}

bool is_signed_write_path(const std::string_view path) {
    return path == "/system/reboot" || path == "/crypto/keys/add" || path == "/crypto/keys/remove" ||
           path == "/crypto/keys/set-flags" || path == "/crypto/bootstrap/install" || path.ends_with("/set");
}

bool is_bootstrap_install_path(const std::string_view path) {
    return path == "/crypto/bootstrap/install";
}

}  // namespace

ExchangeService::ExchangeService(IClock& clock, const IDeviceIdentity& device_identity)
    : services_{&clock, &device_identity, nullptr, nullptr, nullptr},
      registry_(std::span<const CommandDescriptor>{}),
      dispatcher_(registry_, services_) {
    services_.command_registry = &registry_;
}

void ExchangeService::set_commands(const std::span<const CommandDescriptor> commands) {
    registry_.set_commands(commands);
}

void ExchangeService::set_system_status_source(const ISystemStatusSource* const system_status_source) {
    services_.system_status_source = system_status_source;
}

void ExchangeService::set_reboot_controller(ISystemRebootController* const reboot_controller) {
    services_.reboot_controller = reboot_controller;
}

void ExchangeService::set_nonce_source(const IManagementNonceSource* const nonce_source) {
    services_.nonce_source = nonce_source;
}

void ExchangeService::set_key_service(prf::crypto::IKeyService* const key_service) {
    key_service_ = key_service;
}

void ExchangeService::set_bootstrap_service(const prf::crypto::IBootstrapService* const bootstrap_service) {
    bootstrap_service_ = bootstrap_service;
}

void ExchangeService::set_response_signing_policy(const ResponseSigningPolicy policy) {
    response_signing_policy_ = policy;
}

bool ExchangeService::dispatch(const ExchangeRequest& request, const ExchangeBuffers& buffers, ExchangeResponse* const out_response) {
    if (out_response == nullptr || buffers.tx_buffer.empty()) {
        return false;
    }
    if (buffers.rx_scratch.empty()) {
        return false;
    }

    *out_response = ExchangeResponse{};
    ResponseWriter control_response(buffers.tx_buffer);
    std::string_view response_path{};
    const auto write_error_response = [&](const ErrorCode code) {
        control_response.reset(buffers.tx_buffer);
        if (!control_response.wire_begin_error_response(response_path, static_cast<uint64_t>(code))) {
            *out_response = ExchangeResponse{};
            out_response->error_code = to_string(ErrorCode::ServiceUnavailable);
            out_response->error = ErrorCode::ServiceUnavailable;
            return true;
        }
        if (!fill_exchange_response(control_response, false, code, to_string(code), out_response)) {
            *out_response = ExchangeResponse{};
            out_response->error_code = to_string(ErrorCode::ServiceUnavailable);
            out_response->error = ErrorCode::ServiceUnavailable;
        }
        return true;
    };

    if (request.payload.size() > kControlMaxWireBytes) {
        return write_error_response(prf::control::ErrorCode::InvalidRequest);
    }
    const ExchangeGuard guard = try_acquire_exchange_guard();
    if (!guard.owns_lock()) {
        return write_error_response(prf::control::ErrorCode::Busy);
    }

    std::span<const uint8_t> decoded_payload = request.payload;
    prf::cose::CoseSign1View signed_request{};
    std::span<const uint8_t> signer_key_id{};
    bool signature_verified = false;
    bool signed_request_present = false;
    if (request.has_content_format && request.content_format == prf::cose::kCoseSign1ContentFormat) {
        signed_request_present = true;
        if (!prf::cose::cose_sign1_decode_view(request.payload, &signed_request)) {
            return write_error_response(prf::control::ErrorCode::InvalidRequest);
        }
        decoded_payload = signed_request.payload;
        signer_key_id = signed_request.key_id;
        if (decoded_payload.size() > kControlMaxWireBytes) {
            return write_error_response(prf::control::ErrorCode::InvalidRequest);
        }
    }

    std::array<prf::control::RequestArgView, kControlMaxRequestFields> decoded_arg_storage{};
    std::string_view decoded_path{};
    size_t decoded_arg_count = 0u;
    if (!prf::control::protocol::decode_request_payload(decoded_payload, decoded_arg_storage, &decoded_path, &decoded_arg_count)) {
        return write_error_response(prf::control::ErrorCode::InvalidRequest);
    }
    response_path = decoded_path;

    const bool bootstrap_install = is_bootstrap_install_path(decoded_path);
    const bool signed_write = is_signed_write_path(decoded_path);

    if (signed_request_present) {
        if (bootstrap_install) {
            const bool bootstrap_required = bootstrap_service_ != nullptr && bootstrap_service_->bootstrap_required();
            if (!bootstrap_required || signed_request.bootstrap_key.empty() || !signed_request.has_bootstrap_code) {
                return write_error_response(prf::control::ErrorCode::InvalidBootstrapRequest);
            }
            uint8_t expected_code = 0u;
            if (!bootstrap_service_->current_bootstrap_code(&expected_code) || expected_code != signed_request.bootstrap_code) {
                return write_error_response(prf::control::ErrorCode::InvalidBootstrapCode);
            }
            prf::crypto::Ed25519PublicKey bootstrap_key{};
            std::copy(signed_request.bootstrap_key.begin(), signed_request.bootstrap_key.end(), bootstrap_key.begin());
            if (!prf::cose::cose_sign1_verify_with_public_key_view(
                    request.payload,
                    bootstrap_key,
                    buffers.rx_scratch,
                    &signed_request,
                    &signature_verified
                ) ||
                !signature_verified) {
                return write_error_response(prf::control::ErrorCode::InvalidBootstrapRequest);
            }
            prf::crypto::KeyId derived_key_id{};
            if (!prf::crypto::Ed25519::key_id(bootstrap_key, &derived_key_id) ||
                !std::equal(derived_key_id.begin(), derived_key_id.end(), signer_key_id.begin(), signer_key_id.end())) {
                return write_error_response(prf::control::ErrorCode::InvalidBootstrapRequest);
            }
        } else if (!prf::cose::cose_sign1_verify_view(
                       request.payload,
                       key_service_,
                       buffers.rx_scratch,
                       &signed_request,
                       &signature_verified
                   )) {
            return write_error_response(prf::control::ErrorCode::InvalidRequest);
        }
    }

    bool signer_is_admin = false;
    if (signature_verified && key_service_ != nullptr && !signer_key_id.empty()) {
        signer_is_admin = key_service_->is_admin_key(signer_key_id);
    }

    if (signed_write && !signature_verified) {
        return write_error_response(
            bootstrap_install ? prf::control::ErrorCode::InvalidBootstrapRequest : prf::control::ErrorCode::Unauthorized
        );
    }

    bool nonce_valid = false;
    if (signed_write) {
        if (signed_request.nonce.empty()) {
            return write_error_response(prf::control::ErrorCode::NonceRequired);
        }
        if (services_.nonce_source == nullptr) {
            return write_error_response(prf::control::ErrorCode::ServiceUnavailable);
        }
        nonce_valid = services_.nonce_source->matches_current(signed_request.nonce);
        if (!nonce_valid) {
            return write_error_response(prf::control::ErrorCode::NonceStale);
        }
    }

    prf::control::Request control_request{};
    control_request.path = decoded_path;
    control_request.args = std::span<const prf::control::RequestArgView>(decoded_arg_storage.data(), decoded_arg_count);
    control_request.signature_verified = signature_verified;
    control_request.signer_is_admin = signer_is_admin;
    control_request.nonce_valid = nonce_valid;
    control_request.bootstrap_verified = bootstrap_install && signature_verified;
    control_request.signer_key_id = signer_key_id;
    control_request.nonce = signed_request.nonce;
    control_request.bootstrap_key = signed_request.bootstrap_key;

    control_response.reset(buffers.tx_buffer);
    dispatcher_.dispatch(control_request, &control_response);

    if (control_response.overflowed()) {
        return write_error_response(prf::control::ErrorCode::ServiceUnavailable);
    }
    if (!control_response.ok()) {
        ErrorCode error_code = ErrorCode::ServiceUnavailable;
        if (control_response.error_code_enum(&error_code)) {
            return write_error_response(error_code);
        }
        return write_error_response(ErrorCode::ServiceUnavailable);
    }

    out_response->use_changed_code = decoded_path == "/system/reboot";
    if (!fill_exchange_response(control_response, true, ErrorCode::ServiceUnavailable, nullptr, out_response)) {
        *out_response = ExchangeResponse{};
        out_response->error_code = prf::control::to_string(prf::control::ErrorCode::ServiceUnavailable);
        out_response->error = ErrorCode::ServiceUnavailable;
        return true;
    }

    if (response_signing_policy_ == ResponseSigningPolicy::Never) {
        return true;
    }

    std::span<const uint8_t> signed_payload{};
    if (key_service_ != nullptr &&
        prf::cose::cose_sign1_sign_into(
            *key_service_,
            buffers.tx_buffer,
            out_response->payload,
            out_response->has_content_format,
            out_response->content_format,
            buffers.rx_scratch,
            {},
            &signed_payload
        )) {
        out_response->payload = signed_payload;
        out_response->has_content_format = true;
        out_response->content_format = prf::cose::kCoseSign1ContentFormat;
        return true;
    }

    if (response_signing_policy_ == ResponseSigningPolicy::Required) {
        *out_response = ExchangeResponse{};
        out_response->error_code = prf::control::to_string(prf::control::ErrorCode::ServiceUnavailable);
        out_response->error = ErrorCode::ServiceUnavailable;
    }

    return true;
}

}  // namespace prf::control
