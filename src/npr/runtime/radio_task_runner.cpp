#include "npr/runtime/radio_task_runner.hpp"

#include "FreeRTOS.h"
#include "hal/gpio_pin.hpp"
#include "hal/time.hpp"
#include "logger/logger.hpp"
#include "task.h"

namespace {

constexpr TickType_t kInitRetryTicks = pdMS_TO_TICKS(1000);

}  // namespace

namespace npr::rf {

NprRadioTaskRunner::NprRadioTaskRunner(
    NprRuntime& runtime,
    std::atomic<uint8_t>& stage,
    prf::system::ITaskHeartbeatSink* const task_heartbeat_sink,
    const prf::system::TaskHealthTaskId task_id
)
    : runtime_(runtime), stage_(stage), task_heartbeat_sink_(task_heartbeat_sink), task_id_(task_id) {}

void NprRadioTaskRunner::set_config_section(npr::cfg::NprConfigSection* const config) {
    config_ = config;
}

void NprRadioTaskRunner::set_radio_hal(const Si4463Hal* const radio_hal) {
    radio_hal_ = radio_hal;
}

[[noreturn]] void NprRadioTaskRunner::run() {
    if (config_ == nullptr || !config_->valid()) {
        PRF_LOG_ERROR("radio task: missing npr1 config section");
        panic_blink();
    }
    if (radio_hal_ == nullptr) {
        PRF_LOG_ERROR("radio task: missing radio HAL");
        panic_blink();
    }

    stage_.store(1u, std::memory_order_relaxed);  // InitLoop
    while (!runtime_.init(*config_, *radio_hal_)) {
        if (task_heartbeat_sink_ != nullptr) {
            task_heartbeat_sink_->publish_heartbeat(task_id_, prf::hal::time::now_ms());
        }
        PRF_LOG_ERROR("radio task: NPR runtime init failed, retry in 1s");
        stage_.store(2u, std::memory_order_relaxed);  // InitRetryWait
        vTaskDelay(kInitRetryTicks);
        stage_.store(1u, std::memory_order_relaxed);  // InitLoop
    }

    stage_.store(3u, std::memory_order_relaxed);  // WorkerRunning
    runtime_.set_task_heartbeat_sink(task_heartbeat_sink_, task_id_);
    PRF_LOG_INFO("radio task started (core=%d)", static_cast<int>(portGET_CORE_ID()));
    runtime_.radio_worker();
    stage_.store(4u, std::memory_order_relaxed);  // WorkerReturned
    panic_blink();
}

[[noreturn]] void NprRadioTaskRunner::panic_blink() {
    const uint32_t led_pin = prf::hal::GpioPin(PRF_LED_STAT_PIN).valid() ? PRF_LED_STAT_PIN : PRF_LED_TX_PIN;
    const prf::hal::GpioPin led{led_pin};
    for (;;) {
        if (led.valid()) {
            led.write(true);
            prf::hal::time::sleep_ms(100);
            led.write(false);
            prf::hal::time::sleep_ms(100);
        } else {
            prf::hal::time::sleep_ms(200);
        }
    }
}

}  // namespace npr::rf
