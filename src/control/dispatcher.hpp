#pragma once

#include "control/control_services.hpp"
#include "control/registry.hpp"
#include "control/request.hpp"
#include "control/response_writer.hpp"

namespace prf::control {

/// Stateless command dispatcher over registry + shared services.
class Dispatcher final {
public:
    Dispatcher(const CommandRegistry& registry, const ControlServices& services) : registry_(registry), services_(services) {}

    /// Resolves command, checks authorization policy, and runs handler.
    ///
    /// On any routing/auth/dependency failure this function sets `out_response`
    /// to a control error payload.
    void dispatch(const Request& request, ResponseWriter* out_response) const;

private:
    const CommandRegistry& registry_;
    const ControlServices& services_;
};

}  // namespace prf::control
