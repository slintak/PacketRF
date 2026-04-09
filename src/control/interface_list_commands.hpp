#pragma once

#include <array>
#include <span>

#include "control/command_descriptor.hpp"

namespace prf::control {

/// Control adapter that exposes the currently registered interface names.
///
/// This stays in `src/control` because it is transport-neutral glue above
/// module-owned interface command families.
class InterfaceListCommands final {
public:
    explicit InterfaceListCommands(std::span<const char* const> iface_names);

    std::span<const CommandDescriptor> descriptors() const {
        return std::span<const CommandDescriptor>(descriptors_.data(), descriptors_.size());
    }

private:
    static void handle_list(const Request& request, ResponseWriter* out_response, const ControlServices& services, void* user_ctx);
    static void handle_schema(const Request& request, ResponseWriter* out_response, const ControlServices& services, void* user_ctx);

    std::span<const char* const> iface_names_{};
    std::array<CommandDescriptor, 2> descriptors_{};
};

}  // namespace prf::control
