#pragma once

#include <cstdint>

extern "C" {
struct udp_pcb;
}

namespace prf::net {

/// Minimal interface for optional UDP echo service used in diagnostics/tests.
class IUdpEchoService {
public:
    virtual ~IUdpEchoService() = default;
    /// Starts echo service on one UDP port.
    virtual bool start(uint16_t listen_port) = 0;
    /// Stops echo service if running.
    virtual void stop() = 0;
    /// Returns whether echo service is currently active.
    virtual bool is_running() const = 0;
};

/// lwIP-backed UDP echo service implementation.
class UdpEchoService final : public IUdpEchoService {
public:
    bool start(uint16_t listen_port) override;
    void stop() override;
    bool is_running() const override;

private:
    ::udp_pcb* pcb_ = nullptr;
};

/// Returns the default process-wide UDP echo service instance.
IUdpEchoService& default_udp_echo_service();

}  // namespace prf::net
