#include "npr/stats/npr_stats.hpp"

#include <cstddef>

#include "logger/logger.hpp"

namespace npr::rf {

void NprDiagnostics::increment_tx_frames(const uint32_t delta) {
    tx_frames_.fetch_add(delta);
}

void NprDiagnostics::increment_rx_frames(const uint32_t delta) {
    rx_frames_.fetch_add(delta);
}

void NprDiagnostics::increment_fec_drop(const uint32_t delta) {
    fec_drop_count_.fetch_add(delta);
}

void NprDiagnostics::increment_parity_drop_tdma(const uint32_t delta) {
    parity_drop_tdma_.fetch_add(delta);
}

void NprDiagnostics::increment_parity_drop_client_id(const uint32_t delta) {
    parity_drop_client_id_.fetch_add(delta);
}

void NprDiagnostics::increment_filter_drop_address(const uint32_t delta) {
    filter_drop_address_.fetch_add(delta);
}

void NprDiagnostics::increment_signaling_who(const uint32_t delta) {
    signaling_rx_who_.fetch_add(delta);
}

void NprDiagnostics::increment_signaling_connect_req(const uint32_t delta) {
    signaling_rx_connect_req_.fetch_add(delta);
}

void NprDiagnostics::increment_signaling_connect_ack(const uint32_t delta) {
    signaling_rx_connect_ack_.fetch_add(delta);
}

void NprDiagnostics::increment_signaling_connect_nack(const uint32_t delta) {
    signaling_rx_connect_nack_.fetch_add(delta);
}

void NprDiagnostics::increment_signaling_disconnect_req(const uint32_t delta) {
    signaling_rx_disconnect_req_.fetch_add(delta);
}

void NprDiagnostics::increment_signaling_disconnect_ack(const uint32_t delta) {
    signaling_rx_disconnect_ack_.fetch_add(delta);
}

void NprDiagnostics::increment_signaling_end(const uint32_t delta) {
    signaling_rx_end_.fetch_add(delta);
}

void NprDiagnostics::increment_allocation_frame(const uint32_t delta) {
    allocation_frame_count_.fetch_add(delta);
}

void NprDiagnostics::increment_slot_tx_success(const uint32_t delta) {
    slot_tx_success_.fetch_add(delta);
}

void NprDiagnostics::increment_slot_tx_failure(const uint32_t delta) {
    slot_tx_failure_.fetch_add(delta);
}

void NprDiagnostics::increment_tx_connect_req(const uint32_t delta) {
    tx_connect_req_count_.fetch_add(delta);
}

void NprDiagnostics::increment_tx_ipv4_segment(const uint32_t delta) {
    tx_ipv4_segment_count_.fetch_add(delta);
}

void NprDiagnostics::increment_tx_who(const uint32_t delta) {
    tx_who_count_.fetch_add(delta);
}

void NprDiagnostics::increment_tx_null(const uint32_t delta) {
    tx_null_count_.fetch_add(delta);
}

void NprDiagnostics::increment_rx_ipv4_segment(const uint32_t delta) {
    rx_ipv4_segment_count_.fetch_add(delta);
}

void NprDiagnostics::increment_rx_ipv4_segment_index(const uint8_t segment_index, const uint32_t delta) {
    if (segment_index >= rx_ipv4_segment_index_count_.size()) {
        return;
    }
    rx_ipv4_segment_index_count_[segment_index].fetch_add(delta);
}

void NprDiagnostics::increment_rx_ipv4_last_segment(const uint32_t delta) {
    rx_ipv4_last_segment_count_.fetch_add(delta);
}

void NprDiagnostics::increment_reassembly_accept_segment(const uint32_t delta) {
    reassembly_accept_segment_count_.fetch_add(delta);
}

void NprDiagnostics::increment_reassembly_complete(const uint32_t delta) {
    reassembly_complete_count_.fetch_add(delta);
}

void NprDiagnostics::increment_reassembly_drop_gap(const uint32_t delta) {
    reassembly_drop_gap_count_.fetch_add(delta);
}

void NprDiagnostics::increment_reassembly_drop_gap_empty_ctx(const uint32_t delta) {
    reassembly_drop_gap_empty_ctx_count_.fetch_add(delta);
}

void NprDiagnostics::increment_reassembly_drop_gap_active_ctx(const uint32_t delta) {
    reassembly_drop_gap_active_ctx_count_.fetch_add(delta);
}

void NprDiagnostics::increment_reassembly_drop_timeout(const uint32_t delta) {
    reassembly_drop_timeout_count_.fetch_add(delta);
}

void NprDiagnostics::increment_reassembly_drop_overflow(const uint32_t delta) {
    reassembly_drop_overflow_count_.fetch_add(delta);
}

void NprDiagnostics::increment_reassembly_drop_malformed(const uint32_t delta) {
    reassembly_drop_malformed_count_.fetch_add(delta);
}

void NprDiagnostics::increment_reassembly_drop_output_small(const uint32_t delta) {
    reassembly_drop_output_small_count_.fetch_add(delta);
}

void NprDiagnostics::increment_irq_event(const uint32_t delta) {
    irq_event_count_.fetch_add(delta);
}

void NprDiagnostics::increment_irq_serviced(const uint32_t delta) {
    irq_serviced_count_.fetch_add(delta);
}

void NprDiagnostics::increment_irq_empty(const uint32_t delta) {
    irq_empty_count_.fetch_add(delta);
}

void NprDiagnostics::set_sync_age_us(const uint64_t age_us) {
    sync_age_us_.store(age_us);
}

void NprDiagnostics::set_allocation_age_us(const uint64_t age_us) {
    allocation_age_us_.store(age_us);
}

NprDiagnosticsSnapshot NprDiagnostics::snapshot() const {
    std::array<uint32_t, 8> rx_seg_idx{};
    for (size_t i = 0u; i < rx_seg_idx.size(); ++i) {
        rx_seg_idx[i] = rx_ipv4_segment_index_count_[i].load();
    }
    return {
        tx_frames_.load(),
        rx_frames_.load(),
        fec_drop_count_.load(),
        parity_drop_tdma_.load(),
        parity_drop_client_id_.load(),
        filter_drop_address_.load(),
        signaling_rx_who_.load(),
        signaling_rx_connect_req_.load(),
        signaling_rx_connect_ack_.load(),
        signaling_rx_connect_nack_.load(),
        signaling_rx_disconnect_req_.load(),
        signaling_rx_disconnect_ack_.load(),
        signaling_rx_end_.load(),
        allocation_frame_count_.load(),
        slot_tx_success_.load(),
        slot_tx_failure_.load(),
        tx_connect_req_count_.load(),
        tx_ipv4_segment_count_.load(),
        tx_who_count_.load(),
        tx_null_count_.load(),
        rx_ipv4_segment_count_.load(),
        rx_seg_idx,
        rx_ipv4_last_segment_count_.load(),
        reassembly_accept_segment_count_.load(),
        reassembly_complete_count_.load(),
        reassembly_drop_gap_count_.load(),
        reassembly_drop_gap_empty_ctx_count_.load(),
        reassembly_drop_gap_active_ctx_count_.load(),
        reassembly_drop_timeout_count_.load(),
        reassembly_drop_overflow_count_.load(),
        reassembly_drop_malformed_count_.load(),
        reassembly_drop_output_small_count_.load(),
        irq_event_count_.load(),
        irq_serviced_count_.load(),
        irq_empty_count_.load(),
        sync_age_us_.load(),
        allocation_age_us_.load(),
    };
}

void NprDiagnostics::log_snapshot() const {
    const NprDiagnosticsSnapshot s = snapshot();
    NprDiagnosticsSnapshot d = s;
    if (has_last_logged_snapshot_) {
        d.tx_frames -= last_logged_snapshot_.tx_frames;
        d.rx_frames -= last_logged_snapshot_.rx_frames;
        d.fec_drop_count -= last_logged_snapshot_.fec_drop_count;
        d.parity_drop_tdma -= last_logged_snapshot_.parity_drop_tdma;
        d.parity_drop_client_id -= last_logged_snapshot_.parity_drop_client_id;
        d.filter_drop_address -= last_logged_snapshot_.filter_drop_address;
        d.signaling_rx_who -= last_logged_snapshot_.signaling_rx_who;
        d.signaling_rx_connect_req -= last_logged_snapshot_.signaling_rx_connect_req;
        d.signaling_rx_connect_ack -= last_logged_snapshot_.signaling_rx_connect_ack;
        d.signaling_rx_connect_nack -= last_logged_snapshot_.signaling_rx_connect_nack;
        d.signaling_rx_disconnect_req -= last_logged_snapshot_.signaling_rx_disconnect_req;
        d.signaling_rx_disconnect_ack -= last_logged_snapshot_.signaling_rx_disconnect_ack;
        d.signaling_rx_end -= last_logged_snapshot_.signaling_rx_end;
        d.allocation_frame_count -= last_logged_snapshot_.allocation_frame_count;
        d.slot_tx_success -= last_logged_snapshot_.slot_tx_success;
        d.slot_tx_failure -= last_logged_snapshot_.slot_tx_failure;
        d.tx_connect_req_count -= last_logged_snapshot_.tx_connect_req_count;
        d.tx_ipv4_segment_count -= last_logged_snapshot_.tx_ipv4_segment_count;
        d.tx_who_count -= last_logged_snapshot_.tx_who_count;
        d.tx_null_count -= last_logged_snapshot_.tx_null_count;
        d.rx_ipv4_segment_count -= last_logged_snapshot_.rx_ipv4_segment_count;
        for (size_t i = 0u; i < d.rx_ipv4_segment_index_count.size(); ++i) {
            d.rx_ipv4_segment_index_count[i] -= last_logged_snapshot_.rx_ipv4_segment_index_count[i];
        }
        d.rx_ipv4_last_segment_count -= last_logged_snapshot_.rx_ipv4_last_segment_count;
        d.reassembly_accept_segment_count -= last_logged_snapshot_.reassembly_accept_segment_count;
        d.reassembly_complete_count -= last_logged_snapshot_.reassembly_complete_count;
        d.reassembly_drop_gap_count -= last_logged_snapshot_.reassembly_drop_gap_count;
        d.reassembly_drop_gap_empty_ctx_count -= last_logged_snapshot_.reassembly_drop_gap_empty_ctx_count;
        d.reassembly_drop_gap_active_ctx_count -= last_logged_snapshot_.reassembly_drop_gap_active_ctx_count;
        d.reassembly_drop_timeout_count -= last_logged_snapshot_.reassembly_drop_timeout_count;
        d.reassembly_drop_overflow_count -= last_logged_snapshot_.reassembly_drop_overflow_count;
        d.reassembly_drop_malformed_count -= last_logged_snapshot_.reassembly_drop_malformed_count;
        d.reassembly_drop_output_small_count -= last_logged_snapshot_.reassembly_drop_output_small_count;
        d.irq_event_count -= last_logged_snapshot_.irq_event_count;
        d.irq_serviced_count -= last_logged_snapshot_.irq_serviced_count;
        d.irq_empty_count -= last_logged_snapshot_.irq_empty_count;
    }
    last_logged_snapshot_ = s;
    has_last_logged_snapshot_ = true;

    PRF_LOG_DEBUG(
        "npr diag frame: tx=%lu(+%lu) rx=%lu(+%lu) fec_drop=%lu(+%lu) parity_drop(tdma=%lu(+%lu) client=%lu(+%lu)) filter_drop_addr=%lu(+%lu)",
        static_cast<unsigned long>(s.tx_frames),
        static_cast<unsigned long>(d.tx_frames),
        static_cast<unsigned long>(s.rx_frames),
        static_cast<unsigned long>(d.rx_frames),
        static_cast<unsigned long>(s.fec_drop_count),
        static_cast<unsigned long>(d.fec_drop_count),
        static_cast<unsigned long>(s.parity_drop_tdma),
        static_cast<unsigned long>(d.parity_drop_tdma),
        static_cast<unsigned long>(s.parity_drop_client_id),
        static_cast<unsigned long>(d.parity_drop_client_id),
        static_cast<unsigned long>(s.filter_drop_address),
        static_cast<unsigned long>(d.filter_drop_address)
    );
    PRF_LOG_DEBUG(
        "npr diag signaling: who=%lu(+%lu) req=%lu(+%lu) ack=%lu(+%lu) nack=%lu(+%lu) disc_req=%lu(+%lu) disc_ack=%lu(+%lu) end=%lu(+%lu) tdma_alloc=%lu(+%lu)",
        static_cast<unsigned long>(s.signaling_rx_who),
        static_cast<unsigned long>(d.signaling_rx_who),
        static_cast<unsigned long>(s.signaling_rx_connect_req),
        static_cast<unsigned long>(d.signaling_rx_connect_req),
        static_cast<unsigned long>(s.signaling_rx_connect_ack),
        static_cast<unsigned long>(d.signaling_rx_connect_ack),
        static_cast<unsigned long>(s.signaling_rx_connect_nack),
        static_cast<unsigned long>(d.signaling_rx_connect_nack),
        static_cast<unsigned long>(s.signaling_rx_disconnect_req),
        static_cast<unsigned long>(d.signaling_rx_disconnect_req),
        static_cast<unsigned long>(s.signaling_rx_disconnect_ack),
        static_cast<unsigned long>(d.signaling_rx_disconnect_ack),
        static_cast<unsigned long>(s.signaling_rx_end),
        static_cast<unsigned long>(d.signaling_rx_end),
        static_cast<unsigned long>(s.allocation_frame_count),
        static_cast<unsigned long>(d.allocation_frame_count)
    );
    PRF_LOG_DEBUG(
        "npr diag slot: ok=%lu(+%lu) fail=%lu(+%lu) tx(conn=%lu(+%lu) ipv4_seg=%lu(+%lu) who=%lu(+%lu) null=%lu(+%lu))",
        static_cast<unsigned long>(s.slot_tx_success),
        static_cast<unsigned long>(d.slot_tx_success),
        static_cast<unsigned long>(s.slot_tx_failure),
        static_cast<unsigned long>(d.slot_tx_failure),
        static_cast<unsigned long>(s.tx_connect_req_count),
        static_cast<unsigned long>(d.tx_connect_req_count),
        static_cast<unsigned long>(s.tx_ipv4_segment_count),
        static_cast<unsigned long>(d.tx_ipv4_segment_count),
        static_cast<unsigned long>(s.tx_who_count),
        static_cast<unsigned long>(d.tx_who_count),
        static_cast<unsigned long>(s.tx_null_count),
        static_cast<unsigned long>(d.tx_null_count)
    );
    PRF_LOG_DEBUG(
        "npr diag ipv4: rx_seg=%lu(+%lu) idx0=%lu(+%lu) idx1=%lu(+%lu) idx2=%lu(+%lu) idx3=%lu(+%lu) last=%lu(+%lu) accept=%lu(+%lu) reasm(ok=%lu(+%lu) gap=%lu(+%lu) empty=%lu(+%lu) active=%lu(+%lu) timeout=%lu(+%lu) ovf=%lu(+%lu) malformed=%lu(+%lu) out_small=%lu(+%lu))",
        static_cast<unsigned long>(s.rx_ipv4_segment_count),
        static_cast<unsigned long>(d.rx_ipv4_segment_count),
        static_cast<unsigned long>(s.rx_ipv4_segment_index_count[0]),
        static_cast<unsigned long>(d.rx_ipv4_segment_index_count[0]),
        static_cast<unsigned long>(s.rx_ipv4_segment_index_count[1]),
        static_cast<unsigned long>(d.rx_ipv4_segment_index_count[1]),
        static_cast<unsigned long>(s.rx_ipv4_segment_index_count[2]),
        static_cast<unsigned long>(d.rx_ipv4_segment_index_count[2]),
        static_cast<unsigned long>(s.rx_ipv4_segment_index_count[3]),
        static_cast<unsigned long>(d.rx_ipv4_segment_index_count[3]),
        static_cast<unsigned long>(s.rx_ipv4_last_segment_count),
        static_cast<unsigned long>(d.rx_ipv4_last_segment_count),
        static_cast<unsigned long>(s.reassembly_accept_segment_count),
        static_cast<unsigned long>(d.reassembly_accept_segment_count),
        static_cast<unsigned long>(s.reassembly_complete_count),
        static_cast<unsigned long>(d.reassembly_complete_count),
        static_cast<unsigned long>(s.reassembly_drop_gap_count),
        static_cast<unsigned long>(d.reassembly_drop_gap_count),
        static_cast<unsigned long>(s.reassembly_drop_gap_empty_ctx_count),
        static_cast<unsigned long>(d.reassembly_drop_gap_empty_ctx_count),
        static_cast<unsigned long>(s.reassembly_drop_gap_active_ctx_count),
        static_cast<unsigned long>(d.reassembly_drop_gap_active_ctx_count),
        static_cast<unsigned long>(s.reassembly_drop_timeout_count),
        static_cast<unsigned long>(d.reassembly_drop_timeout_count),
        static_cast<unsigned long>(s.reassembly_drop_overflow_count),
        static_cast<unsigned long>(d.reassembly_drop_overflow_count),
        static_cast<unsigned long>(s.reassembly_drop_malformed_count),
        static_cast<unsigned long>(d.reassembly_drop_malformed_count),
        static_cast<unsigned long>(s.reassembly_drop_output_small_count),
        static_cast<unsigned long>(d.reassembly_drop_output_small_count)
    );
    PRF_LOG_DEBUG(
        "npr diag timing+irq: sync_age_us=%llu alloc_age_us=%llu irq(ev=%lu(+%lu) svc=%lu(+%lu) empty=%lu(+%lu))",
        static_cast<unsigned long long>(s.sync_age_us),
        static_cast<unsigned long long>(s.allocation_age_us),
        static_cast<unsigned long>(s.irq_event_count),
        static_cast<unsigned long>(d.irq_event_count),
        static_cast<unsigned long>(s.irq_serviced_count),
        static_cast<unsigned long>(d.irq_serviced_count),
        static_cast<unsigned long>(s.irq_empty_count),
        static_cast<unsigned long>(d.irq_empty_count)
    );
}

}  // namespace npr::rf
