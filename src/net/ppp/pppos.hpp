#pragma once

#include "net/services/udp_echo.hpp"
#include "hal/usb/cdc_io.hpp"

namespace prf::net {

/// Effective PPP IPv4 settings consumed by PPPoS runtime startup.
struct PppIpv4Config final {
    bool enabled = false;
    uint32_t local_ip = 0;
    uint32_t peer_ip = 0;
    bool dns_active = false;
    uint32_t dns_server = 0;
    bool set_as_default_route = false;
};

/// Runtime PPPoS status snapshot exposed to diagnostics and control paths.
struct PpposStatusSnapshot final {
    bool initialized = false;
    bool link_up = false;
    bool relisten_pending = false;
    uint8_t phase = 0u;
    uint32_t tx_bytes = 0u;
    uint32_t rx_bytes = 0u;

    uint8_t cdc_interface = 0u;
    bool cdc_backend_ready = false;
    bool cdc_connected = false;
    uint8_t cdc_line_state = 0u;
    uint32_t cdc_available_bytes = 0u;

    bool netif_available = false;
    char netif_name[8] = {0};
    bool netif_up = false;
    bool netif_link_up = false;
    uint32_t local_ip = 0u;
    uint32_t peer_ip = 0u;
};

/// Interface for components that can publish PPPoS runtime status.
class IPpposStatsSource {
public:
    virtual ~IPpposStatsSource() = default;

    /// Captures current PPPoS runtime snapshot.
    virtual bool status_snapshot(PpposStatusSnapshot* out) const = 0;
};

/// PPPoS runtime facade used by PacketRF networking and control code.
///
/// The service owns PPP bring-up over a caller-supplied USB CDC byte stream and
/// exposes lightweight status snapshots for diagnostics.
class PpposService final : public IPpposStatsSource {
public:
    /// Creates PPP service over a USB CDC byte stream and optional UDP echo helper.
    explicit PpposService(usb::cdc::ICdcIo& cdc, IUdpEchoService& udp_echo);

    /// Initializes PPP service with default or previously configured settings.
    bool init();
    /// Initializes PPP service with explicit IPv4 settings.
    bool init(const PppIpv4Config& cfg);
    /// Returns current link-up state.
    bool link_up() const;
    /// Emits one human-readable status line to diagnostics output.
    void log_status() const;
    /// Captures current PPP runtime snapshot.
    bool status_snapshot(PpposStatusSnapshot* out) const override;

    /// Returns process-wide singleton instance.
    static PpposService& instance();

private:
    usb::cdc::ICdcIo& cdc_;
    IUdpEchoService& udp_echo_;
};

}  // namespace prf::net
