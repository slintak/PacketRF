#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "coap/coap.hpp"
#include "control/limits.hpp"
extern "C" {
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"
}

namespace prf::net {

/// CoAP UDP service abstraction.
///
/// This interface is transport-level only. It receives UDP datagrams, calls a
/// provided `prf::coap::Server`, and sends encoded CoAP responses back to the
/// request source.
class ICoapService {
public:
    virtual ~ICoapService() = default;

    /// Opens UDP listener and starts datagram dispatching.
    virtual bool start(uint16_t listen_port) = 0;

    /// Stops listener and releases UDP resources.
    virtual void stop() = 0;

    /// Returns true when listener PCB is active.
    virtual bool is_running() const = 0;
};

/// lwIP raw-UDP backed CoAP service.
///
/// The service owns one UDP PCB and forwards each inbound datagram to
/// `prf::coap::Server::handle_datagram_into()`.
class CoapService final : public ICoapService {
public:
    /// Creates service bound to one endpoint router instance.
    explicit CoapService(const prf::coap::Server& server, size_t max_datagram_bytes = prf::coap::kCoapMaxDatagramBytes);

    bool start(uint16_t listen_port) override;
    void stop() override;
    bool is_running() const override;

private:
    static void recv_callback(
        void* arg,
        ::udp_pcb* pcb,
        ::pbuf* packet,
        const ::ip_addr_t* remote_addr,
        ::u16_t remote_port
    );

    const prf::coap::Server& server_;
    ::udp_pcb* pcb_ = nullptr;
    size_t max_datagram_bytes_ = 0u;
    std::array<uint8_t, prf::coap::kCoapMaxDatagramBytes> rx_datagram_buffer_{};
    std::array<uint8_t, prf::coap::kCoapMaxDatagramBytes> tx_datagram_buffer_{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> scratch_buffer_{};
    std::array<char, prf::coap::kCoapMaxUriPathBytes> path_buffer_{};
};

}  // namespace prf::net
