#pragma once

#include <cstdint>

namespace npr::rf {

// NPR low-5 uplink buffer state uses value range 0..30.
constexpr uint8_t kMaxUplinkBufferState = 30u;

/// Clamps pending-segment count to NPR low-5 range `0..30`.
/// @param pending_segments Number of pending frames/segments.
/// @return Clamped protocol value for TDMA header low-5 bits.
uint8_t clamp_uplink_buffer_state(uint16_t pending_segments);

/// Computes advertised uplink demand from pending control and IPv4 traffic.
/// @param connect_req_pending Whether CONNECT_REQ is pending.
/// @param who_pending Whether periodic WHO is pending.
/// @param pending_ipv4_segments Number of pending IPv4 segments.
/// @return Demand value encoded for TDMA low-5 bits.
uint8_t compute_uplink_buffer_state(bool connect_req_pending, bool who_pending, uint16_t pending_ipv4_segments);

}  // namespace npr::rf
