#include "serial/control_service_task_runner.hpp"

#include "FreeRTOS.h"
#include "hal/time.hpp"
#include "logger/logger.hpp"
#include "task.h"

namespace {

constexpr TickType_t kRetryTicks = pdMS_TO_TICKS(1000);
constexpr TickType_t kPollTicks = pdMS_TO_TICKS(20);

}  // namespace

namespace prf::serial {

ControlServiceTaskRunner::ControlServiceTaskRunner(
    ControlService& service,
    prf::system::ITaskHeartbeatSink* const task_heartbeat_sink,
    const prf::system::TaskHealthTaskId task_id
)
    : service_(service),
      task_heartbeat_sink_(task_heartbeat_sink),
      task_id_(task_id) {}

[[noreturn]] void ControlServiceTaskRunner::run() {
    PRF_LOG_INFO("serial control service task started (core=%d)", static_cast<int>(portGET_CORE_ID()));

    for (;;) {
        if (task_heartbeat_sink_ != nullptr) {
            task_heartbeat_sink_->publish_heartbeat(task_id_, prf::hal::time::now_ms());
        }

        if (!service_.is_running()) {
            if (!service_.start()) {
                PRF_LOG_WARNING("serial control service: transport start failed, retry in 1s");
                vTaskDelay(kRetryTicks);
                continue;
            }
        }

        service_.service();
        vTaskDelay(kPollTicks);
    }
}

}  // namespace prf::serial
