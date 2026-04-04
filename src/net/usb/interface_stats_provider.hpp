#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "control/response_writer.hpp"

namespace prf::net {

struct UsbNetifStatusSnapshot final {
    bool initialized = false;
    bool ready = false;
    bool link_up = false;
    bool netif_up = false;
    bool netif_link_up = false;
    uint32_t ip = 0u;
    uint32_t subnet_mask = 0u;
    uint32_t gateway = 0u;
    bool dns_active = false;
    uint32_t dns_server = 0u;
    uint64_t rx_frames = 0u;
    uint64_t tx_frames = 0u;
    uint64_t rx_bytes = 0u;
    uint64_t tx_bytes = 0u;
};

class IUsbNetifStatsSource {
public:
    virtual ~IUsbNetifStatsSource() = default;
    virtual bool status_snapshot(UsbNetifStatusSnapshot* out) const = 0;
};

class UsbInterfaceStatsProvider final {
public:
    explicit UsbInterfaceStatsProvider(const IUsbNetifStatsSource& source);

    const char* iface_name() const;
    const char* module_name() const;
    bool connected() const;
    std::span<const char* const> targets() const;
    bool append_target_wire_values(std::string_view target, prf::control::ResponseWriter* out) const;
    size_t target_field_count(std::string_view target) const;

    static constexpr size_t kStatusFieldCount = 10u;
    static constexpr size_t kCountersFieldCount = 4u;

private:
    bool append_status_wire_values(prf::control::ResponseWriter* out) const;
    bool append_counters_wire_values(prf::control::ResponseWriter* out) const;

    const IUsbNetifStatsSource& source_;
};

}  // namespace prf::net
