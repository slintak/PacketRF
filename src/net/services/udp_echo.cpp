#include "net/services/udp_echo.hpp"

extern "C" {
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"
}

namespace {
void udp_echo_recv(
    void* arg,
    udp_pcb* pcb,
    pbuf* packet,
    const ip_addr_t* remote_addr,
    const u16_t remote_port
) {
    (void)arg;
    if (packet == nullptr) {
        return;
    }

    (void)udp_sendto(pcb, packet, remote_addr, remote_port);
    pbuf_free(packet);
}

}  // namespace

namespace prf::net {

bool UdpEchoService::start(const uint16_t listen_port) {
    if (pcb_ != nullptr) {
        return true;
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

    udp_recv(pcb_, udp_echo_recv, this);
    return true;
}

void UdpEchoService::stop() {
    if (pcb_ == nullptr) {
        return;
    }

    udp_recv(pcb_, nullptr, nullptr);
    udp_remove(pcb_);
    pcb_ = nullptr;
}

bool UdpEchoService::is_running() const {
    return pcb_ != nullptr;
}

IUdpEchoService& default_udp_echo_service() {
    static UdpEchoService service;
    return service;
}

}  // namespace prf::net
