#include "net/services/coap_service_task_runner.hpp"

#include "FreeRTOS.h"
#include "hal/time.hpp"
#include "logger/logger.hpp"
#include "net/lwip/runtime.hpp"
#include "task.h"

namespace {

constexpr TickType_t kInitRetryTicks = pdMS_TO_TICKS(1000);
constexpr TickType_t kIdlePollTicks = pdMS_TO_TICKS(250);

}  // namespace

namespace prf::net {

CoapServiceTaskRunner::CoapServiceTaskRunner(
    CoapService& coap_service,
    const uint16_t port,
    prf::system::ITaskHeartbeatSink* const task_heartbeat_sink,
    const prf::system::TaskHealthTaskId task_id
)
    : coap_service_(coap_service),
      port_(port),
      task_heartbeat_sink_(task_heartbeat_sink),
      task_id_(task_id) {}

[[noreturn]] void CoapServiceTaskRunner::run() {
    PRF_LOG_INFO("coap service task started (core=%d)", static_cast<int>(portGET_CORE_ID()));

    while (!LwipRuntime::instance().ready()) {
        if (task_heartbeat_sink_ != nullptr) {
            task_heartbeat_sink_->publish_heartbeat(task_id_, prf::hal::time::now_ms());
        }
        vTaskDelay(kInitRetryTicks);
    }

    for (;;) {
        if (task_heartbeat_sink_ != nullptr) {
            task_heartbeat_sink_->publish_heartbeat(task_id_, prf::hal::time::now_ms());
        }
        if (coap_service_.is_running()) {
            vTaskDelay(kIdlePollTicks);
            continue;
        }

        if (coap_service_.start(port_)) {
            PRF_LOG_INFO("coap service: listening on UDP %u", static_cast<unsigned>(port_));
            vTaskDelay(kIdlePollTicks);
            continue;
        }

        PRF_LOG_WARNING(
            "coap service: start failed on UDP %u, retry in 1s",
            static_cast<unsigned>(port_)
        );
        vTaskDelay(kInitRetryTicks);
    }
}

}  // namespace prf::net
