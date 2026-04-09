#pragma once

#include <array>

#include "control/command_descriptor.hpp"

namespace prf::control {

constexpr size_t kDefaultCommandCount = 7u;

/// Returns the built-in transport-agnostic control commands.
///
/// These commands expose shared process-level functionality such as schema,
/// healthcheck and reboot, while module-owned command families are registered
/// separately by the scenario.
std::array<CommandDescriptor, kDefaultCommandCount> make_default_commands();

}  // namespace prf::control
