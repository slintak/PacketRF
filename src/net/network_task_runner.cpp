#include "net/network_task_runner.hpp"
#include "net/network_task_runner_logic.hpp"

#include <array>
#include <string_view>

#include "FreeRTOS.h"
#include "hal/time.hpp"
#include "logger/logger.hpp"
#include "net/lwip/parp_route_hook.hpp"
#include "task.h"

namespace {

constexpr TickType_t kNetworkPollTicks = pdMS_TO_TICKS(50);
constexpr TickType_t kInitRetryTicks = pdMS_TO_TICKS(1000);
constexpr size_t kMaxIpv4PacketBytes = 1500u;

}  // namespace

namespace prf::net {

NetworkTaskRunner::NetworkTaskRunner(
    INetworkConfigProvider& config_provider,
    Ipv4LinkAdapter& ipv4_link_adapter,
    parp::IParpRoutePolicyProvider* const parp_route_policy_provider,
    const std::span<const EthernetLikeRuntimeBinding> eth_like_runtimes,
    pool::Ipv4PoolManager* const pool_manager,
    dhcps::DhcpServerManager* const dhcp_server_manager,
    prf::system::ITaskHeartbeatSink* const task_heartbeat_sink,
    const prf::system::TaskHealthTaskId task_id
)
    : config_provider_(config_provider),
      ipv4_link_adapter_(ipv4_link_adapter),
      parp_route_policy_provider_(parp_route_policy_provider),
      pool_manager_(pool_manager),
      dhcp_server_manager_(dhcp_server_manager),
      task_heartbeat_sink_(task_heartbeat_sink),
      task_id_(task_id) {
    std::array<EthernetLikeRuntimeRecord, kMaxEthernetLikeInterfaces> records{};
    size_t accepted_count = 0u;
    if (!build_ethernet_like_runtime_registry(
            eth_like_runtimes,
            std::span<EthernetLikeRuntimeRecord>(records.data(), records.size()),
            &accepted_count
        )) {
        eth_like_runtime_overflow_ = true;
        return;
    }
    for (size_t i = 0; i < accepted_count; ++i) {
        eth_like_runtimes_[i].record = records[i];
    }
    eth_like_runtime_count_ = accepted_count;
}

[[noreturn]] void NetworkTaskRunner::run() {
    PRF_LOG_INFO("network task started (core=%d)", static_cast<int>(portGET_CORE_ID()));
    if (eth_like_runtime_overflow_) {
        PRF_LOG_ERROR("network task: invalid ethernet-like runtime registry");
        configASSERT(false);
        for (;;) {
            vTaskDelay(kInitRetryTicks);
        }
    }
    LwipRuntime::instance().set_ipv4_link_adapter(&ipv4_link_adapter_);
    while (!LwipRuntime::instance().init()) {
        if (task_heartbeat_sink_ != nullptr) {
            task_heartbeat_sink_->publish_heartbeat(task_id_, prf::hal::time::now_ms());
        }
        PRF_LOG_ERROR("network task: lwip init failed, retry in 1s");
        vTaskDelay(kInitRetryTicks);
    }
    const TaskHandle_t current_task = xTaskGetCurrentTaskHandle();
    for (size_t i = 0; i < eth_like_runtime_count_; ++i) {
        auto& entry = eth_like_runtimes_[i];
        if (entry.record.runtime != nullptr) {
            entry.record.runtime->set_rx_wakeup_context(current_task);
        }
        if (entry.record.runtime != nullptr && !entry.record.runtime->init()) {
            PRF_LOG_WARNING(
                "network task: %s netif init deferred (backend unavailable or init failed)",
                (entry.record.iface_name_len != 0u) ? entry.record.iface_name.data() : "eth"
            );
        }
    }

#if NET_ENABLE_PPPOS
    bool ppp_started = false;
#endif
    uint32_t last_cfg_rev = 0u;
    bool last_cfg_valid = false;
    const auto publish_parp_route_policy = [&]() {
        if (parp_route_policy_provider_ == nullptr) {
            return;
        }
        parp::ParpRoutePolicySnapshot parp_route_snapshot{};
        if (!parp_route_policy_provider_->build_route_policy_snapshot(&parp_route_snapshot)) {
            PRF_LOG_ERROR("network task: parp route policy build failed");
            lwip::clear_parp_route_policy();
        } else if (parp_route_snapshot.state == parp::ParpRoutePolicySnapshot::State::Invalid) {
            PRF_LOG_ERROR(
                "network task: parp route policy invalid (%s)",
                parp::describe_parp_route_policy_invalid_reason(parp_route_snapshot.invalid_reason)
            );
            lwip::clear_parp_route_policy();
        } else {
            lwip::publish_parp_route_policy(parp_route_snapshot);
        }
    };
    publish_parp_route_policy();
    for (;;) {
        if (task_heartbeat_sink_ != nullptr) {
            task_heartbeat_sink_->publish_heartbeat(task_id_, prf::hal::time::now_ms());
        }
        const uint64_t now_ms = prf::hal::time::now_ms();
        if (pool_manager_ != nullptr) {
            pool_manager_->service_timeouts(now_ms);
        }
        if (dhcp_server_manager_ != nullptr) {
            dhcp_server_manager_->service(now_ms);
        }
        Ipv4NetifConfig netif_cfg{};
        std::array<EthernetLikeConfigSnapshot, kMaxEthernetLikeInterfaces> eth_like_cfgs{};
        size_t eth_like_cfg_count = 0u;
        PppIpv4Config ppp_cfg{};
        const bool snapshot_ok = config_provider_.snapshot_ipv4_config(
            &netif_cfg,
            std::span<EthernetLikeConfigSnapshot>(eth_like_cfgs.data(), eth_like_cfgs.size()),
            &eth_like_cfg_count,
            &ppp_cfg
        );
        const bool cfg_valid = snapshot_ok && netif_cfg.valid;

        if ((cfg_valid != last_cfg_valid) || (cfg_valid && netif_cfg.revision != last_cfg_rev)) {
            (void)LwipRuntime::instance().apply_netif_config(netif_cfg);
            last_cfg_valid = cfg_valid;
        }
        for (size_t i = 0; i < eth_like_runtime_count_; ++i) {
            auto& runtime_entry = eth_like_runtimes_[i];
            if (runtime_entry.record.runtime == nullptr) {
                continue;
            }
            if (!runtime_entry.parp_bound && pool_manager_ != nullptr) {
                const std::string_view iface_name(
                    runtime_entry.record.iface_name.data(),
                    runtime_entry.record.iface_name_len
                );
                if (parp_route_policy_provider_ != nullptr &&
                    parp_route_policy_provider_->bind_runtime(iface_name, runtime_entry.record.runtime, pool_manager_)) {
                    runtime_entry.parp_bound = true;
                    runtime_entry.parp_bind_failed_logged = false;
                    PRF_LOG_INFO(
                        "network task: %.*s parp bound",
                        static_cast<int>(iface_name.size()),
                        iface_name.data()
                    );
                } else if (parp_route_policy_provider_ != nullptr && !runtime_entry.parp_bind_failed_logged) {
                    runtime_entry.parp_bind_failed_logged = true;
                    PRF_LOG_WARNING(
                        "network task: %.*s parp bind pending",
                        static_cast<int>(iface_name.size()),
                        iface_name.data()
                    );
                }
            }

            const Ipv4NetifConfig selected_cfg = prf::net::detail::select_runtime_config(
                std::string_view(runtime_entry.record.iface_name.data(), runtime_entry.record.iface_name_len),
                std::span<const EthernetLikeConfigSnapshot>(eth_like_cfgs.data(), eth_like_cfgs.size()),
                eth_like_cfg_count
            );

            if (prf::net::detail::should_apply_runtime_config(
                    runtime_entry.last_cfg_initialized,
                    runtime_entry.last_cfg,
                    selected_cfg
                )) {
                if (runtime_entry.record.runtime->apply_config(selected_cfg)) {
                    runtime_entry.last_cfg = selected_cfg;
                    runtime_entry.last_cfg_initialized = true;
                    runtime_entry.cfg_apply_failed_logged = false;
                    publish_parp_route_policy();
                } else if (!runtime_entry.cfg_apply_failed_logged) {
                    runtime_entry.cfg_apply_failed_logged = true;
                    PRF_LOG_WARNING(
                        "network task: %.*s config apply deferred (runtime not ready)",
                        static_cast<int>(runtime_entry.record.iface_name_len),
                        runtime_entry.record.iface_name.data()
                    );
                }
            }
        }

        std::array<uint8_t, kMaxIpv4PacketBytes> packet{};
        size_t packet_size = 0u;
        while (ipv4_link_adapter_.dequeue_downlink_ipv4(packet.data(), packet.size(), &packet_size)) {
            (void)LwipRuntime::instance().inject_ipv4_packet(packet.data(), packet_size);
        }
        for (size_t i = 0; i < eth_like_runtime_count_; ++i) {
            if (eth_like_runtimes_[i].record.runtime != nullptr) {
                eth_like_runtimes_[i].record.runtime->service();
            }
        }

        #if NET_ENABLE_PPPOS
        if (snapshot_ok && ppp_cfg.enabled && !ppp_started) {
            if (!PpposService::instance().init(ppp_cfg)) {
                PRF_LOG_ERROR("network task: pppos init failed");
                configASSERT(false);
                for (;;) {
                    vTaskDelay(kInitRetryTicks);
                }
            }
            ppp_started = true;
        }
        #endif

        if (cfg_valid && netif_cfg.revision != last_cfg_rev) {
            last_cfg_rev = netif_cfg.revision;
            PRF_LOG_INFO(
                "network task: applied cfg rev=%lu ip_start=%lu",
                static_cast<unsigned long>(netif_cfg.revision),
                static_cast<unsigned long>(netif_cfg.ip_start)
            );
        }
        (void)ulTaskNotifyTake(pdTRUE, kNetworkPollTicks);
    }
}

}  // namespace prf::net
