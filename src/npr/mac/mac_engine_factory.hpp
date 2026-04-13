#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "npr/config.hpp"
#include "npr/mac/mac_engine.hpp"

namespace prf::net::pool {
class Ipv4PoolManager;
}

namespace npr::rf {

/// Common runtime context shared by all NPR MAC roles during construction.
///
/// `NprRuntime` gathers only role-neutral state here. The factory then chooses
/// a concrete MAC implementation and augments it with any role-specific config
/// derived from the `nprX` section.
struct MacEngineCommonInit final {
    const RadioProfile* profile = nullptr;
    NprDiagnostics* diagnostics = nullptr;
    NprFrameCodec* codec = nullptr;
    std::array<uint8_t, 2u> callsign_prefix{};
    const char* callsign_suffix = nullptr;
    uint64_t who_cadence_us = 0u;
    uint64_t reassembly_timeout_us = 0u;
    uint64_t unslotted_wake_interval_us = 0u;
    uint8_t unslotted_wake_burst_count = 0u;
    prf::net::pool::Ipv4PoolManager* pool_manager = nullptr;
    const char* master_pool_name = nullptr;
};

/// Builds and initializes the MAC engine selected by current NPR config.
///
/// Runtime stays role-neutral and delegates all role-specific construction to
/// this factory. Master/slave-specific config keys are translated here into the
/// narrow `MacInitParams` contract consumed by concrete engines.
std::unique_ptr<IMacEngine> create_mac_engine(
    const npr::cfg::NprConfigSection& config,
    const MacEngineCommonInit& common_init
);

/// Builds and initializes the selected MAC engine in caller-provided storage.
///
/// This is used by firmware runtime to keep the large role-specific MAC object
/// out of newlib heap while preserving the same role/config translation logic
/// as `create_mac_engine(...)`.
///
/// @param config Active NPR config section that selects the concrete role.
/// @param common_init Role-neutral runtime context shared with both MAC roles.
/// @param storage Caller-owned aligned storage buffer.
/// @param storage_size Size of `storage` in bytes.
/// @param out_engine Receives initialized engine pointer on success.
/// @return `true` when one engine was constructed and initialized successfully.
bool create_mac_engine_in_place(
    const npr::cfg::NprConfigSection& config,
    const MacEngineCommonInit& common_init,
    void* storage,
    size_t storage_size,
    IMacEngine** out_engine
);

}  // namespace npr::rf
