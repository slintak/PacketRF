#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace prf::net::eth {

/**
 * \brief Parsed ARP frame metadata emitted by Ethernet-like runtime observer.
 */
struct ArpFrameEvent final {
    bool ingress = true;
    uint16_t operation = 0u;
    std::array<uint8_t, 6> sender_mac{};
    uint32_t sender_ip = 0u;
    std::array<uint8_t, 6> target_mac{};
    uint32_t target_ip = 0u;
};

/**
 * \brief Parses Ethernet II ARP frame into typed event payload.
 *
 * Supported format is Ethernet/IPv4 ARP (`htype=1`, `ptype=0x0800`,
 * `hlen=6`, `plen=4`) with standard 28-byte ARP payload.
 */
bool parse_arp_frame_event(const uint8_t* frame, size_t frame_size, bool ingress, ArpFrameEvent* out);

}  // namespace prf::net::eth
