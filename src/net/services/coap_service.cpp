#include "net/services/coap_service.hpp"

extern "C" {
#include "lwip/ip.h"
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"
}

namespace prf::net {

CoapService::CoapService(const prf::coap::Server& server, const size_t max_datagram_bytes)
    : server_(server),
      max_datagram_bytes_(
          (max_datagram_bytes == 0u || max_datagram_bytes > prf::coap::kCoapMaxDatagramBytes) ? prf::coap::kCoapMaxDatagramBytes
                                                                                               : max_datagram_bytes
      ) {}

bool CoapService::start(const uint16_t listen_port) {
    if (pcb_ != nullptr) {
        return true;
    }
    if (listen_port == 0u || max_datagram_bytes_ == 0u) {
        return false;
    }

    pcb_ = udp_new();
    if (pcb_ == nullptr) {
        return false;
    }

    if (udp_bind(pcb_, IP_ANY_TYPE, listen_port) != ERR_OK) {
        udp_remove(pcb_);
        pcb_ = nullptr;
        return false;
    }

    udp_recv(pcb_, &CoapService::recv_callback, this);
    return true;
}

void CoapService::stop() {
    if (pcb_ == nullptr) {
        return;
    }
    udp_recv(pcb_, nullptr, nullptr);
    udp_remove(pcb_);
    pcb_ = nullptr;
}

bool CoapService::is_running() const {
    return pcb_ != nullptr;
}

void CoapService::recv_callback(
    void* const arg,
    ::udp_pcb* const pcb,
    pbuf* const packet,
    const ip_addr_t* const remote_addr,
    const u16_t remote_port
) {
    auto* const self = static_cast<CoapService*>(arg);
    if (self == nullptr || packet == nullptr || pcb == nullptr || remote_addr == nullptr) {
        if (packet != nullptr) {
            pbuf_free(packet);
        }
        return;
    }

    const u16_t packet_len = packet->tot_len;
    const size_t total_len = static_cast<size_t>(packet_len);
    if (total_len == 0u || total_len > self->max_datagram_bytes_) {
        pbuf_free(packet);
        return;
    }

    const u16_t copied = pbuf_copy_partial(packet, self->rx_datagram_buffer_.data(), packet_len, 0u);
    pbuf_free(packet);
    if (copied != packet_len) {
        return;
    }

    std::span<const uint8_t> encoded_response{};
    const bool response_ready = self->server_.handle_datagram_into(
        std::span<const uint8_t>(self->rx_datagram_buffer_.data(), total_len),
        std::span<uint8_t>(self->tx_datagram_buffer_),
        std::span<uint8_t>(self->scratch_buffer_),
        std::span<char>(self->path_buffer_),
        &encoded_response
    );
    if (!response_ready || encoded_response.empty()) {
        return;
    }
    if (encoded_response.size() > static_cast<size_t>(0xFFFFu)) {
        return;
    }

    pbuf* const response = pbuf_alloc(PBUF_TRANSPORT, static_cast<u16_t>(encoded_response.size()), PBUF_RAM);
    if (response == nullptr) {
        return;
    }
    if (pbuf_take(response, encoded_response.data(), static_cast<u16_t>(encoded_response.size())) != ERR_OK) {
        pbuf_free(response);
        return;
    }

    struct netif* const input_netif = ip_current_input_netif();
    const ip_addr_t* const local_dest = ip_current_dest_addr();
    if (input_netif != nullptr && !ip_addr_isany(local_dest)) {
        (void)udp_sendto_if_src(pcb, response, remote_addr, remote_port, input_netif, local_dest);
    } else if (input_netif != nullptr) {
        (void)udp_sendto_if(pcb, response, remote_addr, remote_port, input_netif);
    } else {
        (void)udp_sendto(pcb, response, remote_addr, remote_port);
    }
    pbuf_free(response);
}

}  // namespace prf::net
