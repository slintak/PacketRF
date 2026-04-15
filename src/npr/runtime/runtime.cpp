#include "npr/runtime/runtime.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>

#include "FreeRTOS.h"
#include "queue.h"
#include "hal/device_identity.hpp"
#include "hal/time.hpp"
#include "logger/logger.hpp"
#include "net/pool/pool_manager.hpp"
#include "npr/callsign_codec.hpp"
#include "npr/stats/npr_stats.hpp"
#include "npr/common/frame_codec.hpp"
#include "npr/network_config.hpp"
#include "npr/mac/mac_engine.hpp"
#include "npr/mac/mac_engine_factory.hpp"
#include "npr/mac/master_mac_engine.hpp"
#include "npr/mac/slave_mac_engine.hpp"
#include "npr/phy/phy_tdm_executor.hpp"
#include "npr/protocol.hpp"
#include "npr/phy/radio_profile_registry.hpp"
#include "npr/runtime/runtime_pool_source_sync.hpp"

namespace {

constexpr uint8_t kDefaultModulationId = 24;
constexpr uint64_t kUsPerSec = 1'000'000ull;
constexpr uint64_t kWhoCadenceUs = 2ull * kUsPerSec;
constexpr uint64_t kIpv4ReassemblyTimeoutUs = 5ull * kUsPerSec;
constexpr uint64_t kWakeBurstIntervalUs = 500'000ull;
constexpr uint8_t kWakeProbeBurstCount = 2u;
constexpr uint32_t kSlotTxSafetyUs = 1000u;
constexpr uint32_t kSlotTxRuntimeGuardUs = 80u;
constexpr size_t kMaxRxPacketsPerWorkerCycle = 4u;
constexpr TickType_t kDisabledWorkerSleepTicks = pdMS_TO_TICKS(1000);

struct RuntimeRadioConfig final {
    // Effective NPR role (after config normalization), forwarded to PHY for
    // role-dependent RX/TX frequency split handling.
    bool role_is_master = false;
    bool radio_rx_only = false;
    uint8_t modulation_id = 0u;
    uint8_t network_id = 0u;
    uint8_t tx_power_raw = 0u;
    float center_frequency_mhz = 437.0f;
    float freq_shift_mhz = 0.0f;
};

struct RuntimeIdentity final {
    std::array<uint8_t, 2u> callsign_prefix{0xA5u, 0x5Au};
    std::array<char, npr::rf::kCallsignSuffixMaxLen + 1u> callsign_suffix{};
    bool callsign_prefix_ok = false;
};

bool read_device_id_for_callsign(uint8_t out_device_id_8[8]) {
    if (out_device_id_8 == nullptr) {
        return false;
    }
    std::array<uint8_t, 8u> board_id{};
    if (!prf::hal::device::read_unique_id_8(&board_id)) {
        return false;
    }
    std::memcpy(out_device_id_8, board_id.data(), board_id.size());
    return true;
}

void format_ipv4(const uint32_t ip, char* out, const size_t out_size) {
    if (out == nullptr || out_size == 0u) {
        return;
    }
    std::snprintf(
        out,
        out_size,
        "%u.%u.%u.%u",
        static_cast<unsigned>((ip >> 24) & 0xFFu),
        static_cast<unsigned>((ip >> 16) & 0xFFu),
        static_cast<unsigned>((ip >> 8) & 0xFFu),
        static_cast<unsigned>(ip & 0xFFu)
    );
}

void log_network_config(const npr::rf::NprNetworkConfig& network_config) {
    char ip_start[20]{};
    char modem_ip[20]{};
    char subnet[20]{};
    char def_route[20]{};
    char dns[20]{};
    format_ipv4(network_config.ip_start, ip_start, sizeof(ip_start));
    format_ipv4(network_config.modem_ip, modem_ip, sizeof(modem_ip));
    format_ipv4(network_config.subnet_mask, subnet, sizeof(subnet));
    format_ipv4(network_config.default_route, def_route, sizeof(def_route));
    format_ipv4(network_config.dns_value, dns, sizeof(dns));

    char master_callsign_display[17]{};
    (void)network_config.master_callsign_display(master_callsign_display, sizeof(master_callsign_display));

    PRF_LOG_INFO(
        "npr netcfg: rev=%lu client_id=0x%02X ip_start=%s ip_size=%lu master_call='%s' modem_ip=%s subnet=%s def_route=%s(%d) dns=%s(%d)",
        static_cast<unsigned long>(network_config.revision),
        static_cast<unsigned>(network_config.client_id),
        ip_start,
        static_cast<unsigned long>(network_config.ip_size),
        master_callsign_display,
        modem_ip,
        subnet,
        def_route,
        network_config.default_route_active ? 1 : 0,
        dns,
        network_config.dns_active ? 1 : 0
    );
}

RuntimeRadioConfig read_runtime_radio_config(const npr::cfg::NprConfigSection& config) {
    RuntimeRadioConfig radio{};
    radio.role_is_master = (npr::cfg::effective_role(config) == npr::cfg::NprRole::Master);
    radio.modulation_id = static_cast<uint8_t>(config.get<npr::cfg::ModulationId>());
    radio.radio_rx_only = config.get<npr::cfg::RxOnly>();
    radio.network_id = static_cast<uint8_t>(config.get<npr::cfg::NetworkId>());
    radio.tx_power_raw = static_cast<uint8_t>(config.get<npr::cfg::TxPowerRaw>());
    radio.center_frequency_mhz = static_cast<float>(config.get<npr::cfg::CenterFrequencyMhz>());
    radio.freq_shift_mhz = static_cast<float>(config.get<npr::cfg::FreqShiftMhz>());
    return radio;
}

const npr::rf::RadioProfile* resolve_active_profile(const RuntimeRadioConfig& radio) {
    const npr::rf::RadioProfile* profile = npr::rf::RadioProfileRegistry::find(radio.modulation_id);
    if (profile != nullptr) {
        return profile;
    }
    const npr::rf::RadioProfile& fallback = npr::rf::RadioProfileRegistry::default_profile();
    PRF_LOG_WARNING(
        "npr runtime: modulation %u not found, fallback to %u",
        static_cast<unsigned>(radio.modulation_id),
        static_cast<unsigned>(kDefaultModulationId)
    );
    return &fallback;
}

RuntimeIdentity read_runtime_identity(const npr::cfg::NprConfigSection& config) {
    RuntimeIdentity identity{};
    identity.callsign_suffix.fill('\0');
    const std::string callsign = config.get<npr::cfg::Callsign>();
    std::snprintf(identity.callsign_suffix.data(), identity.callsign_suffix.size(), "%s", callsign.c_str());
    identity.callsign_suffix[npr::rf::kCallsignSuffixMaxLen] = '\0';
    identity.callsign_prefix_ok = npr::rf::derive_callsign_prefix(identity.callsign_prefix.data(), &read_device_id_for_callsign);
    return identity;
}

bool disable_radio_on_invalid_master_pool(
    const char* const master_pool_name,
    npr::cfg::NprConfigSection& config,
    const prf::net::pool::PoolSnapshot& pool
) {
    // Keep runtime alive but disable radio when persisted master allocation source
    // is invalid. This avoids repeated init failures and gives user a stable state
    // that can be fixed over management interface.
    char ip_start_text[20]{};
    char gateway_text[20]{};
    char dns_text[20]{};
    char mask_text[20]{};
    char pool_start_text[20]{};
    char pool_end_text[20]{};
    format_ipv4(pool.ip_start, ip_start_text, sizeof(ip_start_text));
    format_ipv4(pool.gateway, gateway_text, sizeof(gateway_text));
    format_ipv4(pool.dns_server, dns_text, sizeof(dns_text));
    format_ipv4(pool.subnet_mask, mask_text, sizeof(mask_text));
    format_ipv4(pool.ip_start, pool_start_text, sizeof(pool_start_text));
    const uint64_t pool_end_u64 =
        (pool.ip_size == 0u) ? static_cast<uint64_t>(pool.ip_start) :
                               (static_cast<uint64_t>(pool.ip_start) + static_cast<uint64_t>(pool.ip_size) - 1u);
    const uint32_t pool_end =
        (pool_end_u64 > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())) ?
            std::numeric_limits<uint32_t>::max() :
            static_cast<uint32_t>(pool_end_u64);
    format_ipv4(pool_end, pool_end_text, sizeof(pool_end_text));

    PRF_LOG_ERROR(
        "npr runtime: invalid NPR master pool '%s' (valid=%d ip_start=%s ip_size=%lu subnet=%s gw=%s(%d) dns=%s(%d) range=%s..%s), disabling radio (radio_enabled=0)",
        (master_pool_name != nullptr && master_pool_name[0] != '\0') ? master_pool_name : "<empty>",
        pool.valid ? 1 : 0,
        ip_start_text,
        static_cast<unsigned long>(pool.ip_size),
        mask_text,
        gateway_text,
        pool.gateway_active ? 1 : 0,
        dns_text,
        pool.dns_active ? 1 : 0,
        pool_start_text,
        pool_end_text
    );

    const bool set_ok = config.set<npr::cfg::RadioEnabled>(false);
    const bool commit_ok = set_ok && config.commit();
    if (!commit_ok) {
        PRF_LOG_ERROR("npr runtime: failed to persist radio_enabled=0 after invalid master config");
    }
    return commit_ok;
}

}  // namespace

namespace npr::rf {

struct NprRuntime::Impl final {
    static constexpr size_t kMaxIpv4DatagramBytes = protocol::segmenter::kIpv4MtuBytes;
    static constexpr UBaseType_t kUplinkQueueLength = 8u;
    static constexpr UBaseType_t kDownlinkQueueLength = 16u;
    static constexpr size_t kMacEngineStorageSize =
        (sizeof(MasterMacEngine) > sizeof(SlaveMacEngine)) ? sizeof(MasterMacEngine) : sizeof(SlaveMacEngine);
    static constexpr size_t kMacEngineStorageAlign =
        (alignof(MasterMacEngine) > alignof(SlaveMacEngine)) ? alignof(MasterMacEngine) : alignof(SlaveMacEngine);

    struct Ipv4Datagram final {
        uint16_t size = 0u;
        std::array<uint8_t, kMaxIpv4DatagramBytes> bytes{};
    };

    /// Common runtime lifecycle state owned outside role-specific MAC engines.
    bool initialized = false;
    bool radio_disabled_logged = false;
    bool disabled_by_config = false;
    bool phy_ready_seen = false;
    prf::system::ITaskHeartbeatSink* task_heartbeat_sink = nullptr;
    prf::system::TaskHealthTaskId task_id = prf::system::TaskHealthTaskId::Radio1;
    prf::net::pool::IPoolSourceSink* pool_source_sink = nullptr;
    prf::net::pool::Ipv4PoolManager* pool_manager = nullptr;
    detail::PoolSourcePublishState pool_source_state{};

    /// Common runtime services shared by both NPR roles.
    const RadioProfile* active_profile = nullptr;
    NprDiagnostics diagnostics{};
    NprFrameCodec codec{&diagnostics};
    alignas(kMacEngineStorageAlign) std::array<std::byte, kMacEngineStorageSize> mac_engine_storage{};
    IMacEngine* mac_engine = nullptr;
    PhyTdmExecutor phy_tdm_executor{};

    /// Runtime-owned orchestration policy that remains outside MAC role logic.
    bool radio_rx_only = false;

    /// Queue boundary between generic host networking and NPR runtime.
    QueueHandle_t ipv4_uplink_queue = nullptr;
    QueueHandle_t ipv4_downlink_queue = nullptr;

    void drain_uplink_queue_to_mac();
    bool run_phy_iteration(uint64_t* out_now_us);
    void process_rx_packets(size_t max_packets);
    void run_mac_tick(uint64_t now_us, MacTickPlan* out_tick_plan);
    void handle_unslotted_tx(uint64_t now_us, MacUnslottedAction action);
    void handle_slot_burst_tx();
    void publish_periodic_mac_diag(uint64_t now_us);
    void drain_downlink_queue_from_mac();
    void sync_pool_source_snapshot();
};

void NprRuntime::Impl::drain_uplink_queue_to_mac() {
    if (ipv4_uplink_queue == nullptr) {
        return;
    }
    Ipv4Datagram uplink{};
    while (xQueueReceive(ipv4_uplink_queue, &uplink, 0) == pdTRUE) {
        if (mac_engine == nullptr || !mac_engine->enqueue_ipv4_uplink_packet(uplink.bytes.data(), uplink.size)) {
            (void)xQueueSendToFront(ipv4_uplink_queue, &uplink, 0);
            break;
        }
    }
}

bool NprRuntime::Impl::run_phy_iteration(uint64_t* const out_now_us) {
    if (out_now_us == nullptr) {
        return false;
    }
    phy_tdm_executor.worker_iteration();
    const uint64_t now_us = prf::hal::time::now_us();
    *out_now_us = now_us;
    const bool phy_ready = phy_tdm_executor.radio_ready();
    if (!phy_ready) {
        phy_ready_seen = false;
        return false;
    }
    if (!phy_ready_seen) {
        phy_ready_seen = true;
        if (mac_engine != nullptr) {
            mac_engine->reset(now_us);
        }
    }
    return true;
}

void NprRuntime::Impl::process_rx_packets(const size_t max_packets) {
    size_t processed = 0u;
    PhyRxPacket rx{};
    while (processed < max_packets && phy_tdm_executor.pop_received_packet(&rx)) {
        MacRxProcessResult rx_result{};
        if (mac_engine == nullptr || !mac_engine->process_received_packet(
                rx.bytes.data(),
                rx.size,
                rx.packet_time_us,
                rx.local_rssi_valid,
                rx.local_rssi,
                &rx_result
            )) {
            continue;
        }
        if (rx_result.have_master_ta_feedback) {
            phy_tdm_executor.apply_master_ta_feedback(rx_result.master_ta_feedback_us, rx.packet_time_us);
        }
        if (rx_result.network_config_changed) {
            NprNetworkConfig network_config{};
            if (mac_engine->network_config_snapshot(&network_config)) {
                log_network_config(network_config);
            }
        }
        ++processed;
    }
}

void NprRuntime::Impl::sync_pool_source_snapshot() {
    detail::sync_pool_source_snapshot_from_runtime(pool_source_sink, true, mac_engine, &pool_source_state);
}

void NprRuntime::Impl::run_mac_tick(const uint64_t now_us, MacTickPlan* const out_tick_plan) {
    if (out_tick_plan == nullptr) {
        return;
    }
    *out_tick_plan = {};

    MacTickInput mac_tick{};
    mac_tick.now_us = now_us;
    mac_tick.radio_rx_only = radio_rx_only;
    mac_tick.slot_alarm_armed = phy_tdm_executor.slot_alarm_armed();
    mac_tick.tx_prep_advance_us = phy_tdm_executor.tx_prep_advance_us();
    mac_tick.sync_tx_stale_limit_us = phy_tdm_executor.sync_tx_stale_limit_us();

    if (mac_engine == nullptr) {
        return;
    }

    mac_engine->tick(mac_tick, out_tick_plan);
    if (out_tick_plan->reassembly_timeout_drops > 0u) {
        diagnostics.increment_reassembly_drop_timeout(out_tick_plan->reassembly_timeout_drops);
    }

    switch (out_tick_plan->slot_alarm_action) {
        case MacSlotAlarmAction::Arm:
            PRF_LOG_DEBUG(
                "npr runtime: slot alarm arm at=%llu target=%llu",
                static_cast<unsigned long long>(out_tick_plan->slot_alarm_time_us),
                static_cast<unsigned long long>(out_tick_plan->slot_target_time_us)
            );
            phy_tdm_executor.apply_slot_alarm_plan(
                PhySlotAlarmAction::Arm,
                out_tick_plan->slot_alarm_time_us,
                out_tick_plan->slot_target_time_us
            );
            break;
        case MacSlotAlarmAction::Clear:
            phy_tdm_executor.apply_slot_alarm_plan(PhySlotAlarmAction::Clear, 0u, 0u);
            break;
        case MacSlotAlarmAction::None:
            break;
    }
}

void NprRuntime::Impl::handle_unslotted_tx(
    const uint64_t now_us,
    const MacUnslottedAction action
) {
    if (mac_engine == nullptr || action == MacUnslottedAction::None) {
        return;
    }
    MacUnslottedTxPlan tx_plan{};
    const bool planned = mac_engine->plan_unslotted_tx(now_us, action, &tx_plan);
    const char* const mode_name =
        (action == MacUnslottedAction::WakeProbe) ? "wake-probe" :
        (action == MacUnslottedAction::ConnectReq) ? "discovery" :
        (action == MacUnslottedAction::DisconnectReq) ? "disconnect" :
        (action == MacUnslottedAction::SignalingReply) ? "reply" :
        (action == MacUnslottedAction::WhoBroadcast) ? "who" :
        "none";
    const bool sent =
        planned && tx_plan.frame_size > 0u && phy_tdm_executor.transmit_unslotted_frame(tx_plan.frame.data(), tx_plan.frame_size, now_us);
    if (sent) {
        mac_engine->on_tx_success(tx_plan.kind, now_us);
        PRF_LOG_DEBUG(
            "npr phy: unslotted tx ok mode=%s cid=0x%02X",
            mode_name,
            static_cast<unsigned>(mac_engine->client_id())
        );
    } else {
        mac_engine->on_tx_failure();
        PRF_LOG_WARNING(
            "npr phy: unslotted tx failed mode=%s",
            mode_name
        );
    }
    mac_engine->on_unslotted_tx_result(action, sent, now_us);
}

void NprRuntime::Impl::handle_slot_burst_tx() {
    const uint64_t consume_now_us = prf::hal::time::now_us();
    PhySlotTxOpportunity slot_opp{};
    if (!phy_tdm_executor.consume_slot_tx_opportunity(consume_now_us, &slot_opp) || !slot_opp.due) {
        return;
    }
    PRF_LOG_DEBUG(
        "npr runtime: slot due top=%u target=%llu now=%llu",
        static_cast<unsigned>(slot_opp.top_flag ? 1u : 0u),
        static_cast<unsigned long long>(slot_opp.slot_target_us),
        static_cast<unsigned long long>(consume_now_us)
    );
    if (slot_opp.drop_due_to_late) {
        if (mac_engine != nullptr) {
            mac_engine->on_tx_failure();
        }
        phy_tdm_executor.finalize_slotted_tx_burst();
        return;
    }

    if (mac_engine == nullptr) {
        phy_tdm_executor.finalize_slotted_tx_burst();
        return;
    }

    const uint32_t slot_budget_us = mac_engine->slot_budget_us();
    const SlotTxTimeBudget slot_budget{slot_opp.slot_target_us, slot_budget_us};
    uint32_t sent_in_slot = 0u;
    uint64_t burst_now_us = consume_now_us;

    while (mac_engine->should_continue_slot_burst(sent_in_slot, burst_now_us, slot_budget)) {
        const bool first_in_slot = (sent_in_slot == 0u);
        MacSlotBurstPlanInput burst_plan{};
        burst_plan.slot_top_flag = slot_opp.top_flag;
        burst_plan.sent_in_slot = sent_in_slot;
        burst_plan.now_us = burst_now_us;
        burst_plan.slot_budget = slot_budget;
        burst_plan.slot_tx_safety_us = kSlotTxSafetyUs;
        burst_plan.estimated_ipv4_tx_us = phy_tdm_executor.estimate_frame_tx_duration_us(SlotTxFrameKind::Ipv4, first_in_slot);
        burst_plan.estimated_signaling_tx_us = phy_tdm_executor.estimate_frame_tx_duration_us(SlotTxFrameKind::ConnectReq, first_in_slot);
        burst_plan.estimated_null_tx_us = phy_tdm_executor.estimate_frame_tx_duration_us(SlotTxFrameKind::NullFrame, first_in_slot);
        burst_plan.allow_ipv4 = true;

        MacSlotBurstPlanResult burst_result{};
        if (!mac_engine->plan_slot_burst_tx(burst_plan, &burst_result)) {
            mac_engine->on_tx_failure();
            break;
        }
        if (mac_engine->on_slot_burst_plan_result(burst_result) != MacSlotBurstPlanAction::Transmit) {
            break;
        }

        const uint32_t runtime_estimated_tx_us = std::max(
            burst_result.estimated_tx_us,
            phy_tdm_executor.estimate_frame_tx_duration_us_for_size(burst_result.frame_size, first_in_slot)
        );
        const uint64_t tx_call_us = prf::hal::time::now_us();
        if (slot_budget.valid()) {
            const uint64_t slot_end_us = slot_budget.slot_end_us();
            const uint64_t required_end_us =
                tx_call_us +
                static_cast<uint64_t>(runtime_estimated_tx_us) +
                static_cast<uint64_t>(kSlotTxRuntimeGuardUs);
            if (tx_call_us >= slot_end_us || required_end_us > slot_end_us) {
                break;
            }
        }
        const bool sent = phy_tdm_executor.transmit_slotted_frame(
            burst_result.frame.data(),
            burst_result.frame_size,
            tx_call_us
        );
        PRF_LOG_DEBUG(
            "npr runtime: slot tx kind=%u sent=%u bytes=%lu top=%u idx=%lu",
            static_cast<unsigned>(burst_result.kind),
            static_cast<unsigned>(sent ? 1u : 0u),
            static_cast<unsigned long>(burst_result.frame_size),
            static_cast<unsigned>(first_in_slot ? 1u : 0u),
            static_cast<unsigned long>(sent_in_slot)
        );
        const uint64_t tx_done_us = prf::hal::time::now_us();
        const MacSlotBurstTxFeedback feedback{
            burst_result.kind,
            sent,
            tx_call_us,
            tx_done_us,
            slot_budget,
            runtime_estimated_tx_us,
            burst_result.continue_burst_after_success,
        };
        const bool continue_burst = mac_engine->on_slot_burst_tx_result(feedback);
        if (!sent) {
            break;
        }
        ++sent_in_slot;
        if (burst_result.kind == SlotTxFrameKind::Ipv4) {
            PRF_LOG_DEBUG(
                "npr phy: IPv4 seg tx ok mode=slot frame=%lu burst=%lu",
                static_cast<unsigned long>(burst_result.frame_size),
                static_cast<unsigned long>(sent_in_slot)
            );
        }
        if (!continue_burst) {
            break;
        }

        burst_now_us = prf::hal::time::now_us();
    }

    phy_tdm_executor.finalize_slotted_tx_burst();
}

void NprRuntime::Impl::publish_periodic_mac_diag(const uint64_t now_us) {
    if (mac_engine == nullptr) {
        return;
    }
    diagnostics.set_sync_age_us(mac_engine->sync_age_us(now_us));
    diagnostics.set_allocation_age_us(mac_engine->allocation_age_us(now_us));
    mac_engine->log_signaling_stats_periodic(now_us);
}

void NprRuntime::Impl::drain_downlink_queue_from_mac() {
    if (ipv4_downlink_queue == nullptr) {
        return;
    }
    Ipv4Datagram downlink{};
    size_t downlink_size = 0u;
    while (mac_engine != nullptr && mac_engine->peek_ipv4_downlink_packet(
        downlink.bytes.data(),
        downlink.bytes.size(),
        &downlink_size
    )) {
        downlink.size = static_cast<uint16_t>(downlink_size);
        if (xQueueSend(ipv4_downlink_queue, &downlink, 0) != pdTRUE) {
            break;
        }
        if (!mac_engine->consume_ipv4_downlink_packet()) {
            break;
        }
        downlink_size = 0u;
    }
}

NprRuntime::NprRuntime()
    : impl_(std::make_unique<Impl>()) {}

NprRuntime::~NprRuntime() = default;

NprRuntime& NprRuntime::instance() {
    static NprRuntime runtime;
    return runtime;
}

bool NprRuntime::init(npr::cfg::NprConfigSection& config, const Si4463Hal& radio_hal) {
    Impl& state = *impl_;
    if (state.initialized) {
        return true;
    }

    const bool radio_enabled = config.get<npr::cfg::RadioEnabled>();
    if (!radio_enabled) {
        if (!state.radio_disabled_logged) {
            PRF_LOG_INFO("npr runtime: radio disabled by config (radio_enabled=0)");
            state.radio_disabled_logged = true;
        }
        state.disabled_by_config = true;
        state.initialized = true;
        return true;
    }
    state.radio_disabled_logged = false;
    state.disabled_by_config = false;
    const std::string master_pool_name = npr::cfg::effective_master_pool(config);

    if (npr::cfg::effective_role(config) == npr::cfg::NprRole::Master) {
        prf::net::pool::PoolSnapshot master_pool{};
        const bool pool_ok =
            state.pool_manager != nullptr &&
            state.pool_manager->snapshot_pool(master_pool_name.c_str(), &master_pool) &&
            master_pool.valid &&
            master_pool.ip_size >= 2u &&
            master_pool.ip_start != 0u;
        if (!pool_ok) {
            (void)disable_radio_on_invalid_master_pool(master_pool_name.c_str(), config, master_pool);
            state.disabled_by_config = true;
            state.initialized = true;
            return true;
        }
    }

    const RuntimeRadioConfig radio = read_runtime_radio_config(config);
    const RuntimeIdentity identity = read_runtime_identity(config);

    state.radio_rx_only = radio.radio_rx_only;
    state.active_profile = resolve_active_profile(radio);

    PRF_LOG_INFO(
        "npr runtime: modulation=%u frame=%luus slot=%luus slot_red=%luus x8=%luus preamble[min=%u,max=%u] byte=%luus cfg=%luB",
        static_cast<unsigned>(state.active_profile->modulation_id),
        static_cast<unsigned long>(state.active_profile->tdma_frame_duration_us),
        static_cast<unsigned long>(state.active_profile->microslot_duration_us),
        static_cast<unsigned long>(state.active_profile->reduced_microslot_duration_us),
        static_cast<unsigned long>(state.active_profile->tdma_multiframe_x8_duration_us),
        static_cast<unsigned>(state.active_profile->min_preamble_bytes),
        static_cast<unsigned>(state.active_profile->max_preamble_bytes),
        static_cast<unsigned long>(state.active_profile->approx_byte_duration_us),
        static_cast<unsigned long>(state.active_profile->si4463_config_size)
    );

    if (!state.phy_tdm_executor.init(
            *state.active_profile,
            state.diagnostics,
            state.codec,
            radio.role_is_master,
            radio.radio_rx_only,
            radio.network_id,
            radio.tx_power_raw,
            radio.center_frequency_mhz,
            radio.freq_shift_mhz,
            radio_hal
        )) {
        PRF_LOG_ERROR("npr runtime: failed to bind PHY TDM executor");
        return false;
    }

    PRF_LOG_INFO(
        "npr runtime: identity prefix=%02X%02X callsign='%s'%s",
        static_cast<unsigned>(identity.callsign_prefix[0]),
        static_cast<unsigned>(identity.callsign_prefix[1]),
        identity.callsign_suffix.data(),
        identity.callsign_prefix_ok ? "" : " (fallback prefix)"
    );

    const MacEngineCommonInit mac_init{
        state.active_profile,
        &state.diagnostics,
        &state.codec,
        identity.callsign_prefix,
        identity.callsign_suffix.data(),
        kWhoCadenceUs,
        kIpv4ReassemblyTimeoutUs,
        kWakeBurstIntervalUs,
        kWakeProbeBurstCount,
        state.pool_manager,
        master_pool_name.c_str(),
    };
    PRF_LOG_INFO("npr runtime: mac factory begin");
    IMacEngine* mac_engine = nullptr;
    const bool mac_created = create_mac_engine_in_place(
        config,
        mac_init,
        state.mac_engine_storage.data(),
        state.mac_engine_storage.size(),
        &mac_engine
    );
    PRF_LOG_INFO("npr runtime: mac factory end");
    if (!mac_created || mac_engine == nullptr) {
        PRF_LOG_ERROR("npr runtime: failed to init MAC scheduler");
        return false;
    }
    state.mac_engine = mac_engine;

    state.ipv4_uplink_queue = xQueueCreate(Impl::kUplinkQueueLength, sizeof(Impl::Ipv4Datagram));
    state.ipv4_downlink_queue = xQueueCreate(Impl::kDownlinkQueueLength, sizeof(Impl::Ipv4Datagram));
    if (state.ipv4_uplink_queue == nullptr || state.ipv4_downlink_queue == nullptr) {
        PRF_LOG_ERROR("npr runtime: failed to create IPv4 runtime queues");
        return false;
    }
    state.phy_ready_seen = false;
    state.initialized = true;
    return true;
}

void NprRuntime::set_task_heartbeat_sink(
    prf::system::ITaskHeartbeatSink* const task_heartbeat_sink,
    const prf::system::TaskHealthTaskId task_id
) {
    impl_->task_heartbeat_sink = task_heartbeat_sink;
    impl_->task_id = task_id;
}

void NprRuntime::set_pool_source_sink(prf::net::pool::IPoolSourceSink* const pool_source_sink) {
    if (!impl_) {
        return;
    }
    impl_->pool_source_sink = pool_source_sink;
    impl_->pool_source_state = {};
}

void NprRuntime::set_pool_manager(prf::net::pool::Ipv4PoolManager* const pool_manager) {
    if (!impl_) {
        return;
    }
    impl_->pool_manager = pool_manager;
}

const RadioProfile* NprRuntime::active_profile() const {
    return impl_->active_profile;
}

NprDiagnostics& NprRuntime::diagnostics() {
    return impl_->diagnostics;
}

bool NprRuntime::diagnostics_snapshot(NprDiagnosticsSnapshot* const out) const {
    if (out == nullptr) {
        return false;
    }
    const Impl& state = *impl_;
    if (!state.initialized || state.disabled_by_config) {
        return false;
    }
    *out = state.diagnostics.snapshot();
    return true;
}

size_t NprRuntime::who_cache_snapshot(
    SignalingWhoEntry* const out_entries,
    const size_t max_entries,
    uint64_t* const out_now_us
) const {
    if (out_now_us != nullptr) {
        *out_now_us = 0u;
    }
    const Impl& state = *impl_;
    if (!state.initialized || state.disabled_by_config || out_entries == nullptr || max_entries == 0u) {
        return 0u;
    }
    if (out_now_us != nullptr) {
        *out_now_us = prf::hal::time::now_us();
    }
    if (state.mac_engine == nullptr) {
        return 0u;
    }
    return state.mac_engine->who_cache_snapshot(out_entries, max_entries);
}

void NprRuntime::radio_worker() {
    Impl& state = *impl_;
    if (!state.initialized) {
        PRF_LOG_ERROR("npr runtime: radio_worker called before init");
        return;
    }
    if (state.disabled_by_config) {
        PRF_LOG_INFO("npr runtime: worker idle (radio disabled by config)");
        for (;;) {
            if (state.task_heartbeat_sink != nullptr) {
                state.task_heartbeat_sink->publish_heartbeat(state.task_id, prf::hal::time::now_ms());
            }
            vTaskDelay(kDisabledWorkerSleepTicks);
        }
    }
    for (;;) {
        if (state.task_heartbeat_sink != nullptr) {
            state.task_heartbeat_sink->publish_heartbeat(state.task_id, prf::hal::time::now_ms());
        }
        state.drain_uplink_queue_to_mac();

        uint64_t now_us = 0u;
        const bool phy_ready = state.run_phy_iteration(&now_us);
        if (!detail::finalize_pool_source_after_phy_iteration(
                state.pool_source_sink,
                phy_ready,
                state.mac_engine,
                &state.pool_source_state
            )) {
            continue;
        }

        // Apply freshly received downlink frames (including TDMA allocation)
        // before consuming any due slot TX opportunity, so TX always follows
        // the newest allocation available in this worker cycle.
        state.process_rx_packets(kMaxRxPacketsPerWorkerCycle);
        now_us = prf::hal::time::now_us();
        MacTickPlan tick_plan{};
        state.run_mac_tick(now_us, &tick_plan);
        state.sync_pool_source_snapshot();
        state.handle_unslotted_tx(now_us, tick_plan.unslotted_action);
        state.handle_slot_burst_tx();
        state.publish_periodic_mac_diag(now_us);
        state.drain_downlink_queue_from_mac();
    }
}

bool NprRuntime::link_connected() const {
    const Impl& state = *impl_;
    if (!state.initialized || state.disabled_by_config) {
        return false;
    }
    return state.mac_engine != nullptr && state.mac_engine->connected();
}

bool NprRuntime::network_config_snapshot(NprNetworkConfig* const out) const {
    const Impl& state = *impl_;
    if (!state.initialized || state.disabled_by_config) {
        return false;
    }
    return state.mac_engine != nullptr && state.mac_engine->network_config_snapshot(out);
}

bool NprRuntime::enqueue_ipv4_uplink(const uint8_t* const packet, const size_t packet_size) {
    Impl& state = *impl_;
    if (
        !state.initialized ||
        state.disabled_by_config ||
        packet == nullptr ||
        packet_size == 0u ||
        packet_size > Impl::kMaxIpv4DatagramBytes ||
        state.ipv4_uplink_queue == nullptr
    ) {
        return false;
    }
    Impl::Ipv4Datagram datagram{};
    datagram.size = static_cast<uint16_t>(packet_size);
    std::memcpy(datagram.bytes.data(), packet, packet_size);
    return xQueueSend(state.ipv4_uplink_queue, &datagram, 0) == pdTRUE;
}

bool NprRuntime::dequeue_ipv4_downlink(uint8_t* const out, const size_t out_capacity, size_t* const out_size) {
    const Impl& state = *impl_;
    if (out_size != nullptr) {
        *out_size = 0u;
    }
    if (!state.initialized || state.disabled_by_config || out == nullptr || out_size == nullptr || state.ipv4_downlink_queue == nullptr) {
        return false;
    }
    Impl::Ipv4Datagram datagram{};
    if (xQueueReceive(state.ipv4_downlink_queue, &datagram, 0) != pdTRUE) {
        return false;
    }
    if (datagram.size == 0u || datagram.size > out_capacity || datagram.size > Impl::kMaxIpv4DatagramBytes) {
        return false;
    }
    std::memcpy(out, datagram.bytes.data(), datagram.size);
    *out_size = datagram.size;
    return true;
}

}  // namespace npr::rf
