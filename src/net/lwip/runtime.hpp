#pragma once

#include <cstddef>
#include <cstdint>

namespace prf::net {

/// Snapshot of lwIP internal heap counters (`lwip_stats.mem`).
///
/// Values are available only when lwIP statistics are enabled at build time.
/// When unavailable, `available` is `false` and numeric fields are zero.
struct LwipHeapStats final {
    bool available = false;
    uint32_t total_bytes = 0u;
    uint32_t used_bytes = 0u;
    uint32_t free_bytes = 0u;
    uint32_t peak_used_bytes = 0u;
    uint32_t alloc_error_count = 0u;
};

struct Ipv4NetifConfig final {
    bool valid = false;
    uint32_t revision = 0;
    uint32_t ip_start = 0;
    uint32_t subnet_mask = 0;
    uint32_t default_route = 0;
    bool default_route_active = false;
    uint32_t dns_value = 0;
    bool dns_active = false;
    uint32_t modem_ip = 0;
    bool set_as_default_route = false;
};

class Ipv4LinkAdapter {
public:
    virtual ~Ipv4LinkAdapter() = default;

    virtual size_t mtu_bytes() const = 0;
    virtual bool enqueue_uplink_ipv4(const uint8_t* packet, size_t packet_size) = 0;
    virtual bool dequeue_downlink_ipv4(uint8_t* out, size_t out_capacity, size_t* out_size) = 0;
};

class LwipRuntime final {
public:
    /// Binds uplink/downlink adapter used by NPR-side managed interface.
    void set_ipv4_link_adapter(Ipv4LinkAdapter* adapter);

    bool init();
    bool ready() const;
    /// Returns `true` when at least one managed IPv4 interface is up and has an address.
    bool ipv4_ready() const;
    /// Returns `true` when managed NPR-side interface is configured and up.
    bool netif_ready() const;
    /// Applies IPv4 configuration to managed NPR-side interface.
    bool apply_netif_config(const Ipv4NetifConfig& cfg);
    /// Injects one downlink IPv4 packet into managed NPR-side interface input path.
    bool inject_ipv4_packet(const uint8_t* packet, size_t packet_size);
    /// Returns lwIP heap counters when statistics are enabled.
    bool memory_stats(LwipHeapStats* out) const;
    void log_status() const;
    void log_counters() const;

    static LwipRuntime& instance();

private:
    struct State;
    State* state_ = nullptr;
};

}  // namespace prf::net
