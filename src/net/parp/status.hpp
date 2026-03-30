#pragma once

#include <cstdint>
#include <string>

namespace prf::net::parp {

/// Runtime PARP status and counters exposed through `/interface/<if>/parp`.
struct ParpStatusSnapshot final {
    bool enabled = false;
    bool valid = false;
    const char* mode = "standard";
    const char* match = "in-range";
    std::string pool{};
    std::string target_interface{};
    uint32_t subnet_ip = 0u;
    uint32_t subnet_mask = 0u;
    uint64_t requests_seen = 0u;
    uint64_t replies_sent = 0u;
    uint64_t replies_suppressed = 0u;
    uint64_t match_hits = 0u;
    uint64_t invalid_config_events = 0u;
};

/// Read-only status source used by Ethernet control commands.
class IParpStatusSource {
public:
    virtual ~IParpStatusSource() = default;
    virtual bool status_snapshot(ParpStatusSnapshot* out) const = 0;
};

}  // namespace prf::net::parp
