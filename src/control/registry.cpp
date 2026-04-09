#include "control/registry.hpp"

namespace prf::control {

const CommandDescriptor* CommandRegistry::find(const std::string_view path) const {
    const CommandDescriptor* prefix_match = nullptr;
    size_t prefix_length = 0u;
    for (const auto& command : commands_) {
        if (command.path == nullptr || command.handler == nullptr) {
            continue;
        }
        const std::string_view command_path(command.path);
        if (command.match_mode == MatchMode::Exact && path == command_path) {
            return &command;
        }
        if (command.match_mode != MatchMode::Prefix) {
            continue;
        }
        if (!path.starts_with(command_path)) {
            continue;
        }
        if (command_path.size() > prefix_length) {
            prefix_match = &command;
            prefix_length = command_path.size();
        }
    }
    return prefix_match;
}

}  // namespace prf::control
