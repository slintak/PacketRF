#include "npr/stats/npr_stats.hpp"

namespace npr::rf {

// Host unit tests for pure codec logic do not need full runtime diagnostics/logger linkage.
// Provide a minimal symbol stub for the diagnostic methods referenced by NprFrameCodec.
void NprDiagnostics::increment_parity_drop_tdma(const uint32_t) {}
void NprDiagnostics::increment_parity_drop_client_id(const uint32_t) {}
void NprDiagnostics::increment_tx_frames(const uint32_t) {}
void NprDiagnostics::increment_fec_drop(const uint32_t) {}
void NprDiagnostics::increment_rx_frames(const uint32_t) {}

}  // namespace npr::rf
