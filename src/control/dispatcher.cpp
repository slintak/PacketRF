#include "control/dispatcher.hpp"

namespace prf::control {

namespace {

bool authorized(const AuthPolicy policy, const Request& request) {
    switch (policy) {
        case AuthPolicy::PublicRead:
            return true;
        case AuthPolicy::Signed:
            return request.signature_verified;
        case AuthPolicy::AdminOnly:
            return request.signature_verified && request.signer_is_admin;
        default:
            return false;
    }
}

}  // namespace

void Dispatcher::dispatch(const Request& request, ResponseWriter* const out_response) const {
    if (out_response == nullptr || request.path.empty()) {
        if (out_response != nullptr) {
            out_response->set_error(ErrorCode::InvalidRequest);
        }
        return;
    }

    const CommandDescriptor* const command = registry_.find(request.path);
    if (command == nullptr) {
        out_response->set_error(ErrorCode::NotFound);
        return;
    }
    if (!authorized(command->auth_policy, request)) {
        out_response->set_error(ErrorCode::Unauthorized);
        return;
    }

    command->handler(request, out_response, services_, command->user_ctx);
}

}  // namespace prf::control
