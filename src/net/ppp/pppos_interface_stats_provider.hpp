#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

#include "control/response_writer.hpp"
#include "net/ppp/pppos.hpp"

namespace prf::net {

/// PPPoS implementation of generic interface stats provider.
///
/// This adapter exposes PPPoS runtime status and basic counters through
/// `/interface/<iface>/*` control interface resources.
class PpposInterfaceStatsProvider final {
public:
    explicit PpposInterfaceStatsProvider(const IPpposStatsSource& source);

    const char* iface_name() const;
    const char* module_name() const;
    bool connected() const;
    std::span<const char* const> targets() const;
    bool append_target_wire_values(std::string_view target, prf::control::ResponseWriter* out) const;
    size_t target_field_count(std::string_view target) const;

private:
    void initialize_iface_name();
    bool append_status_wire_values(prf::control::ResponseWriter* out) const;
    bool append_counters_wire_values(prf::control::ResponseWriter* out) const;
    bool read_snapshot(PpposStatusSnapshot* out) const;

    const IPpposStatsSource& source_;
    std::string iface_name_{"pp"};
};

}  // namespace prf::net
