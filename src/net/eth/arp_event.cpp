#include "net/eth/arp_event.hpp"

#include <cstring>

namespace prf::net::eth {

namespace {

constexpr uint16_t kEtherTypeArp = 0x0806u;
constexpr size_t kEthernetHeaderBytes = 14u;
constexpr size_t kArpPayloadBytes = 28u;
constexpr uint16_t kArpHtypeEthernet = 1u;
constexpr uint16_t kArpPtypeIpv4 = 0x0800u;
constexpr uint8_t kArpHlenMac = 6u;
constexpr uint8_t kArpPlenIpv4 = 4u;

uint16_t load_be16(const uint8_t* const in) {
    return static_cast<uint16_t>((static_cast<uint16_t>(in[0]) << 8) | static_cast<uint16_t>(in[1]));
}

uint32_t load_be32(const uint8_t* const in) {
    return (static_cast<uint32_t>(in[0]) << 24) |
           (static_cast<uint32_t>(in[1]) << 16) |
           (static_cast<uint32_t>(in[2]) << 8) |
           static_cast<uint32_t>(in[3]);
}

}  // namespace

bool parse_arp_frame_event(
    const uint8_t* const frame,
    const size_t frame_size,
    const bool ingress,
    ArpFrameEvent* const out
) {
    if (frame == nullptr || out == nullptr || frame_size < (kEthernetHeaderBytes + kArpPayloadBytes)) {
        return false;
    }
    if (load_be16(frame + 12u) != kEtherTypeArp) {
        return false;
    }

    const uint8_t* const arp = frame + kEthernetHeaderBytes;
    if (load_be16(arp + 0u) != kArpHtypeEthernet || load_be16(arp + 2u) != kArpPtypeIpv4 ||
        arp[4u] != kArpHlenMac || arp[5u] != kArpPlenIpv4) {
        return false;
    }

    *out = ArpFrameEvent{};
    out->ingress = ingress;
    out->operation = load_be16(arp + 6u);
    std::memcpy(out->sender_mac.data(), arp + 8u, out->sender_mac.size());
    out->sender_ip = load_be32(arp + 14u);
    std::memcpy(out->target_mac.data(), arp + 18u, out->target_mac.size());
    out->target_ip = load_be32(arp + 24u);
    return true;
}

}  // namespace prf::net::eth
