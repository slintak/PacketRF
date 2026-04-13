#include "npr/mac/mac_engine_factory.hpp"

#include <cstdint>
#include <memory>

#include "logger/logger.hpp"
#include "net/pool/pool_manager.hpp"
#include "npr/mac/master_mac_engine.hpp"
#include "npr/mac/slave_mac_engine.hpp"

namespace npr::rf {

namespace {

MacInitParams build_slave_mac_init_params(
    const npr::cfg::NprConfigSection& config,
    const MacEngineCommonInit& common_init
) {
    MacInitParams init{};
    init.profile = common_init.profile;
    init.diagnostics = common_init.diagnostics;
    init.codec = common_init.codec;
    init.callsign_prefix = common_init.callsign_prefix;
    init.callsign_suffix = common_init.callsign_suffix;
    init.requested_ip_size = static_cast<uint32_t>(npr::cfg::effective_slave_ip_pool(config));
    init.min_requested_ip_size = static_cast<uint32_t>(npr::cfg::kMinRequestedIpPoolSize);
    init.who_cadence_us = common_init.who_cadence_us;
    init.reassembly_timeout_us = common_init.reassembly_timeout_us;
    init.unslotted_wake_interval_us = common_init.unslotted_wake_interval_us;
    init.unslotted_wake_burst_count = common_init.unslotted_wake_burst_count;
    return init;
}

MacInitParams build_master_mac_init_params(
    const npr::cfg::NprConfigSection& config,
    const MacEngineCommonInit& common_init
) {
    (void)config;
    MacInitParams init{};
    init.profile = common_init.profile;
    init.diagnostics = common_init.diagnostics;
    init.codec = common_init.codec;
    init.callsign_prefix = common_init.callsign_prefix;
    init.callsign_suffix = common_init.callsign_suffix;
    init.min_requested_ip_size = static_cast<uint32_t>(npr::cfg::kMinRequestedIpPoolSize);
    init.who_cadence_us = common_init.who_cadence_us;
    init.reassembly_timeout_us = common_init.reassembly_timeout_us;
    init.unslotted_wake_interval_us = common_init.unslotted_wake_interval_us;
    init.unslotted_wake_burst_count = common_init.unslotted_wake_burst_count;
    init.pool_manager = common_init.pool_manager;
    init.master_pool_name = common_init.master_pool_name;

    if (init.pool_manager == nullptr ||
        init.master_pool_name == nullptr ||
        init.master_pool_name[0] == '\0') {
        return init;
    }
    prf::net::pool::PoolSnapshot snapshot{};
    if (!init.pool_manager->snapshot_pool(init.master_pool_name, &snapshot) ||
        !snapshot.valid ||
        snapshot.ip_size < 1u) {
        return init;
    }
    init.master_ip = snapshot.ip_start;
    init.master_subnet_mask = snapshot.subnet_mask;
    init.master_gateway = snapshot.gateway;
    init.master_gateway_active = snapshot.gateway_active;
    init.master_dns = snapshot.dns_server;
    init.master_dns_active = snapshot.dns_active;
    init.master_pool_start = snapshot.ip_start;
    const uint64_t pool_end_u64 =
        static_cast<uint64_t>(snapshot.ip_start) + static_cast<uint64_t>(snapshot.ip_size) - 1u;
    init.master_pool_end =
        (pool_end_u64 > static_cast<uint64_t>(UINT32_MAX)) ? UINT32_MAX : static_cast<uint32_t>(pool_end_u64);
    return init;
}

template <typename EngineT>
bool create_mac_engine_instance(
    const MacInitParams& init,
    void* const storage,
    const size_t storage_size,
    IMacEngine** const out_engine
) {
    if (storage == nullptr || out_engine == nullptr || storage_size < sizeof(EngineT)) {
        if (out_engine != nullptr) {
            *out_engine = nullptr;
        }
        return false;
    }
    auto* const engine = new (storage) EngineT();
    if (!engine->init(init)) {
        engine->~EngineT();
        *out_engine = nullptr;
        return false;
    }
    *out_engine = engine;
    return true;
}

}  // namespace

std::unique_ptr<IMacEngine> create_mac_engine(
    const npr::cfg::NprConfigSection& config,
    const MacEngineCommonInit& common_init
) {
    std::unique_ptr<IMacEngine> mac_engine{};
    MacInitParams init{};
    switch (npr::cfg::effective_role(config)) {
        case npr::cfg::NprRole::Slave:
            PRF_LOG_INFO(
                "npr mac factory: alloc slave engine size=%lu",
                static_cast<unsigned long>(sizeof(SlaveMacEngine))
            );
            mac_engine = std::make_unique<SlaveMacEngine>();
            PRF_LOG_INFO("npr mac factory: slave engine allocated");
            init = build_slave_mac_init_params(config, common_init);
            break;
        case npr::cfg::NprRole::Master:
            PRF_LOG_INFO(
                "npr mac factory: alloc master engine size=%lu",
                static_cast<unsigned long>(sizeof(MasterMacEngine))
            );
            mac_engine = std::make_unique<MasterMacEngine>();
            PRF_LOG_INFO("npr mac factory: master engine allocated");
            init = build_master_mac_init_params(config, common_init);
            break;
    }
    if (mac_engine == nullptr || !mac_engine->init(init)) {
        return nullptr;
    }
    return mac_engine;
}

bool create_mac_engine_in_place(
    const npr::cfg::NprConfigSection& config,
    const MacEngineCommonInit& common_init,
    void* const storage,
    const size_t storage_size,
    IMacEngine** const out_engine
) {
    if (out_engine == nullptr) {
        return false;
    }
    *out_engine = nullptr;

    MacInitParams init{};
    switch (npr::cfg::effective_role(config)) {
        case npr::cfg::NprRole::Slave:
            PRF_LOG_INFO(
                "npr mac factory: place slave engine size=%lu",
                static_cast<unsigned long>(sizeof(SlaveMacEngine))
            );
            init = build_slave_mac_init_params(config, common_init);
            return create_mac_engine_instance<SlaveMacEngine>(init, storage, storage_size, out_engine);
        case npr::cfg::NprRole::Master:
            PRF_LOG_INFO(
                "npr mac factory: place master engine size=%lu",
                static_cast<unsigned long>(sizeof(MasterMacEngine))
            );
            init = build_master_mac_init_params(config, common_init);
            return create_mac_engine_instance<MasterMacEngine>(init, storage, storage_size, out_engine);
    }
    return false;
}

}  // namespace npr::rf
