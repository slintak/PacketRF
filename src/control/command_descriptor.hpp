#pragma once

#include "control/auth_policy.hpp"
#include "control/control_services.hpp"
#include "control/request.hpp"
#include "control/response_writer.hpp"

namespace prf::control {

/// Path matching mode used by dispatcher lookup.
enum class MatchMode : uint8_t {
    /// Handler is selected only when request path exactly equals descriptor path.
    Exact = 0,
    /// Handler is selected when request path starts with descriptor path.
    Prefix = 1,
};

/// Signature of one control command handler callback.
///
/// `out_response` is caller-owned and must be filled only through `ResponseWriter`.
using HandlerFn = void (*)(const Request& request, ResponseWriter* out_response, const ControlServices& services, void* user_ctx);

/// One static command table entry consumed by CommandRegistry/Dispatcher.
struct CommandDescriptor final {
    /// Command path prefix or exact path according to `match_mode`.
    const char* path = nullptr;
    /// Lookup semantics for `path`.
    MatchMode match_mode = MatchMode::Exact;
    /// Authorization policy evaluated before invoking handler.
    AuthPolicy auth_policy = AuthPolicy::PublicRead;
    /// Callback invoked on successful route and authorization.
    HandlerFn handler = nullptr;
    /// Opaque module-owned pointer passed back to `handler`.
    void* user_ctx = nullptr;
};

}  // namespace prf::control
