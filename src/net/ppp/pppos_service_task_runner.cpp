#include "net/ppp/pppos_service_task_runner.hpp"

#include "FreeRTOS.h"
#include "logger/logger.hpp"
#include "task.h"
#include "hal/usb/cdc_io.hpp"

namespace {

constexpr TickType_t kPppServicePollTicks = pdMS_TO_TICKS(1);

}  // namespace

namespace prf::net {

[[noreturn]] void PpposServiceTaskRunner::run() {
    PRF_LOG_INFO("pppos service task started (core=%d)", static_cast<int>(portGET_CORE_ID()));
    for (;;) {
        (void)prf::usb::cdc::init();
        prf::usb::cdc::service();
        vTaskDelay(kPppServicePollTicks);
    }
}

}  // namespace prf::net
