#pragma once

#include <cstddef>
#include <cstdint>

namespace prf::net::eth {

/**
 * \brief Ethernet II header length used by lwIP netif adapter.
 */
inline constexpr uint16_t kEthernetHeaderBytes = 14u;

/**
 * \brief Default maximum Ethernet frame size without FCS.
 *
 * The value is 1514 bytes = 14-byte Ethernet header + 1500-byte payload.
 */
inline constexpr uint16_t kDefaultFrameBytesNoFcs = 1514u;

/**
 * \brief Default IPv4 payload MTU for Ethernet links.
 */
inline constexpr uint16_t kDefaultIpv4MtuBytes = 1500u;

/**
 * \brief Converts backend frame contract value to lwIP L3 MTU.
 *
 * \param frame_bytes_no_fcs Maximum full L2 Ethernet frame size (header + payload,
 *        excluding FCS) reported by HAL backend.
 * \return IPv4 payload MTU used by lwIP.
 */
constexpr uint16_t lwip_mtu_from_frame_bytes_no_fcs(const size_t frame_bytes_no_fcs) {
    return (frame_bytes_no_fcs >= kEthernetHeaderBytes)
               ? static_cast<uint16_t>(frame_bytes_no_fcs - kEthernetHeaderBytes)
               : kDefaultIpv4MtuBytes;
}

}  // namespace prf::net::eth
