#pragma once

#include <atomic>
#include <cstdint>

#include "npr/runtime/runtime.hpp"
#include "system/task_health.hpp"

namespace npr::rf {

/// NPR radio worker task runner.
///
/// This runner owns task-level initialization retry loop and transitions into
/// `NprRuntime::radio_worker()` once init succeeds. It does not own config
/// storage or hardware setup. Those are prepared externally and injected.
class NprRadioTaskRunner final {
public:
    NprRadioTaskRunner(
        NprRuntime& runtime,
        std::atomic<uint8_t>& stage,
        prf::system::ITaskHeartbeatSink* task_heartbeat_sink = nullptr,
        prf::system::TaskHealthTaskId task_id = prf::system::TaskHealthTaskId::Radio1
    );

    /// Injects opened NPR config section used at runtime init.
    void set_config_section(npr::cfg::NprConfigSection* config);
    /// Injects prepared SI4463 HAL binding used at runtime init.
    void set_radio_hal(const Si4463Hal* radio_hal);

    /// Runs radio task loop forever.
    [[noreturn]] void run();

private:
    [[noreturn]] static void panic_blink();

    NprRuntime& runtime_;
    std::atomic<uint8_t>& stage_;
    prf::system::ITaskHeartbeatSink* task_heartbeat_sink_ = nullptr;
    prf::system::TaskHealthTaskId task_id_ = prf::system::TaskHealthTaskId::Radio1;
    npr::cfg::NprConfigSection* config_ = nullptr;
    const Si4463Hal* radio_hal_ = nullptr;
};

}  // namespace npr::rf
