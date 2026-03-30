#pragma once

#include <array>
#include <cstdint>

#include "net/eth/arp_event.hpp"

namespace prf::net::parp {

/// Canonical Ethernet II ARP frame size for Ethernet/IPv4 payload.
constexpr size_t kArpEthernetIpv4FrameBytes = 42u;

/// Builds one Ethernet II ARP reply frame from parsed request metadata.
///
/// Reply source MAC is always the ingress interface MAC.
bool build_arp_reply_frame(
    const eth::ArpFrameEvent& request,
    const std::array<uint8_t, 6>& ingress_mac,
    std::array<uint8_t, kArpEthernetIpv4FrameBytes>* out_frame
);

}  // namespace prf::net::parp
