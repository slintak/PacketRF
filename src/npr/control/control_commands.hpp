#pragma once

#include <array>
#include <span>
#include <string>
#include <string_view>

#include "control/command_descriptor.hpp"
#include "npr/config.hpp"
#include "npr/control/interface_stats_provider.hpp"

namespace npr::rf {

/// Control adapter that exposes NPR interface state and mutable config
/// under `/interface/<iface>/...`.
///
/// This type belongs to the NPR control/integration layer, because it binds
/// generic control-interface requests to NPR runtime observability/config sources.
class NprControlCommands final {
public:
    NprControlCommands(INprStatsSource& stats_source, npr::cfg::NprConfigSection& config_section, std::string iface_name);

    const char* iface_name() const { return iface_name_.c_str(); }

    std::span<const prf::control::CommandDescriptor> descriptors() const {
        return std::span<const prf::control::CommandDescriptor>(descriptors_.data(), descriptors_.size());
    }

private:
    struct ReadTarget final {
        std::string_view name;
        bool (NprControlCommands::*handler)(prf::control::ResponseWriter* out) const;
    };

    static void handle_interface(const prf::control::Request& request, prf::control::ResponseWriter* out_response, const prf::control::ControlServices& services, void* user_ctx);
    bool dispatch_read_target(std::string_view target, prf::control::ResponseWriter* out_response) const;

    bool append_status(prf::control::ResponseWriter* out) const;
    bool append_config(prf::control::ResponseWriter* out) const;
    bool append_counters(prf::control::ResponseWriter* out) const;
    bool append_neighbors(prf::control::ResponseWriter* out) const;
    bool append_schema(prf::control::ResponseWriter* out) const;
    bool apply_set(const prf::control::Request& request, prf::control::ResponseWriter* out_response);

    INprStatsSource& stats_source_;
    npr::cfg::NprConfigSection& config_section_;
    std::string iface_name_{};
    std::string prefix_path_{};
    std::array<ReadTarget, 5> read_targets_{};
    std::array<prf::control::CommandDescriptor, 1> descriptors_{};
};

}  // namespace npr::rf
