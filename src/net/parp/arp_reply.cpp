#include "net/parp/arp_reply.hpp"

#include <cstring>

namespace prf::net::parp {

namespace {

void store_be16(uint8_t* const out, const uint16_t value) {
    out[0] = static_cast<uint8_t>((value >> 8) & 0xFFu);
    out[1] = static_cast<uint8_t>(value & 0xFFu);
}

void store_be32(uint8_t* const out, const uint32_t value) {
    out[0] = static_cast<uint8_t>((value >> 24) & 0xFFu);
    out[1] = static_cast<uint8_t>((value >> 16) & 0xFFu);
    out[2] = static_cast<uint8_t>((value >> 8) & 0xFFu);
    out[3] = static_cast<uint8_t>(value & 0xFFu);
}

}  // namespace

bool build_arp_reply_frame(
    const eth::ArpFrameEvent& request,
    const std::array<uint8_t, 6>& ingress_mac,
    std::array<uint8_t, kArpEthernetIpv4FrameBytes>* const out_frame
) {
    if (out_frame == nullptr || request.operation != 1u) {
        return false;
    }
    out_frame->fill(0u);
    uint8_t* const frame = out_frame->data();

    // Ethernet header.
    std::memcpy(frame + 0u, request.sender_mac.data(), 6u);
    std::memcpy(frame + 6u, ingress_mac.data(), 6u);
    store_be16(frame + 12u, 0x0806u);

    // ARP payload (Ethernet/IPv4 reply).
    store_be16(frame + 14u, 0x0001u);  // htype
    store_be16(frame + 16u, 0x0800u);  // ptype
    frame[18u] = 0x06u;                // hlen
    frame[19u] = 0x04u;                // plen
    store_be16(frame + 20u, 0x0002u);  // operation reply

    // Sender in reply is ingress MAC + requested target IP.
    std::memcpy(frame + 22u, ingress_mac.data(), 6u);
    store_be32(frame + 28u, request.target_ip);

    // Target in reply is original requester.
    std::memcpy(frame + 32u, request.sender_mac.data(), 6u);
    store_be32(frame + 38u, request.sender_ip);
    return true;
}

}  // namespace prf::net::parp
