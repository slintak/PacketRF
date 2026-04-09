#pragma once

#include <span>
#include <string_view>

#include "control/command_descriptor.hpp"

namespace prf::control {

/// Immutable-like view over currently registered command descriptors.
class CommandRegistry final {
public:
    /// Constructs registry over caller-owned command table view.
    explicit CommandRegistry(std::span<const CommandDescriptor> commands) : commands_(commands) {}
    /// Replaces active command table view.
    void set_commands(std::span<const CommandDescriptor> commands) { commands_ = commands; }
    /// Returns current command table view.
    std::span<const CommandDescriptor> commands() const { return commands_; }

    /// Finds best matching command descriptor for request path.
    ///
    /// Returns `nullptr` when no descriptor matches.
    const CommandDescriptor* find(std::string_view path) const;

private:
    std::span<const CommandDescriptor> commands_{};
};

}  // namespace prf::control
