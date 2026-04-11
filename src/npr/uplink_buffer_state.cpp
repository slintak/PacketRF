#include "npr/uplink_buffer_state.hpp"

namespace npr::rf {

uint8_t clamp_uplink_buffer_state(const uint16_t pending_segments) {
    return static_cast<uint8_t>(pending_segments > kMaxUplinkBufferState ? kMaxUplinkBufferState : pending_segments);
}

uint8_t compute_uplink_buffer_state(
    const bool connect_req_pending,
    const bool who_pending,
    const uint16_t pending_ipv4_segments
) {
    uint16_t needed = pending_ipv4_segments;
    if (connect_req_pending) {
        ++needed;
    }
    if (who_pending) {
        ++needed;
    }
    return clamp_uplink_buffer_state(needed);
}

}  // namespace npr::rf

