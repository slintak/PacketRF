#pragma once

#if defined(FW_ENABLE_FREERTOS) && (FW_ENABLE_FREERTOS == 1)
#include "FreeRTOS.h"
#include "semphr.h"
#else
#include <mutex>
#endif

namespace prf::config {

class SpinMutex final {
public:
#if defined(FW_ENABLE_FREERTOS) && (FW_ENABLE_FREERTOS == 1)
    SpinMutex() : handle_(xSemaphoreCreateMutex()) {}
#else
    SpinMutex() = default;
#endif

#if defined(FW_ENABLE_FREERTOS) && (FW_ENABLE_FREERTOS == 1)
    void lock() {
        configASSERT(handle_ != nullptr);
        (void)xSemaphoreTake(handle_, portMAX_DELAY);
    }

    void unlock() {
        configASSERT(handle_ != nullptr);
        (void)xSemaphoreGive(handle_);
    }
#else
    void lock() {
        mutex_.lock();
    }

    void unlock() {
        mutex_.unlock();
    }
#endif

    SpinMutex(const SpinMutex&) = delete;
    SpinMutex& operator=(const SpinMutex&) = delete;

    SpinMutex(SpinMutex&&) = delete;
    SpinMutex& operator=(SpinMutex&&) = delete;

private:
#if defined(FW_ENABLE_FREERTOS) && (FW_ENABLE_FREERTOS == 1)
    SemaphoreHandle_t handle_ = nullptr;
#else
    std::mutex mutex_{};
#endif
};

}  // namespace prf::config
