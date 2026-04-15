#pragma once

#include <cstddef>
#include <cstdint>

#include "net/interface_config.hpp"
#include "net/lwip/runtime.hpp"
#include "net/network_task_runner.hpp"
#include "net/routing_config.hpp"
#include "npr/network_config.hpp"
#include "npr/runtime/runtime.hpp"

namespace npr::rf {

/// NPR-to-generic networking bridge used by shared network task runner.
class NprNetworkBridge final : public prf::net::IPrimaryNetifConfigProvider, public prf::net::Ipv4LinkAdapter {
public:
    /// Binds bridge to NPR runtime instance that owns queueing and network config.
    /// @param runtime NPR runtime instance.
    explicit NprNetworkBridge(NprRuntime& runtime);
    /// Deprecated no-op retained for compatibility with existing runtime wiring.
    void set_npr_config(const npr::cfg::NprConfigSection* npr_config);

    /// Collects current NPR role-specific routed netif snapshot.
    ///
    /// Today this consumes slave-learned CONNECT_ACK state. Future master mode
    /// sources netif settings from local NPR config while still keeping
    /// host-side service interfaces outside `src/npr`.
    /// @param netif_cfg Output npX/lwIP netif configuration.
    /// @return true when NPR runtime has valid network config.
    bool snapshot_primary_ipv4_config(prf::net::Ipv4NetifConfig* netif_cfg) override;

    /// Returns NPR IPv4 MTU supported by frame segmenter.
    size_t mtu_bytes() const override;
    /// Enqueues IPv4 uplink packet from lwIP towards NPR uplink queue.
    /// @return true when packet was accepted for transmission.
    bool enqueue_uplink_ipv4(const uint8_t* packet, size_t packet_size) override;
    /// Dequeues IPv4 downlink packet from NPR towards lwIP input path.
    /// @return true when a packet was produced.
    bool dequeue_downlink_ipv4(uint8_t* out, size_t out_capacity, size_t* out_size) override;

private:
    NprRuntime& runtime_;
};

namespace detail {
bool build_netif_config_from_runtime_snapshot(
    const NprNetworkConfig& cfg,
    prf::net::Ipv4NetifConfig* netif_cfg
);
bool clear_netif_config(prf::net::Ipv4NetifConfig* netif_cfg);
}  // namespace detail

}  // namespace npr::rf
