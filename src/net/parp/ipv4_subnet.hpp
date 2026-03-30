#pragma once

#include <cstdint>

namespace prf::net::parp {

/// Returns true when `ip_be` belongs to `network_ip_be/subnet_mask_be`.
///
/// All inputs are IPv4 values in network-byte-order representation used by the
/// PacketRF network stack.
bool ipv4_is_in_subnet(uint32_t ip_be, uint32_t network_ip_be, uint32_t subnet_mask_be);

}  // namespace prf::net::parp

