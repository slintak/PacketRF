#include "hal/time.hpp"

#include "pico/stdlib.h"
#include "pico/time.h"

namespace prf::hal::time {

uint64_t now_us() {
    return to_us_since_boot(get_absolute_time());
}

uint32_t now_ms() {
    return to_ms_since_boot(get_absolute_time());
}

void sleep_us(const uint32_t us) {
    ::sleep_us(us);
}

void sleep_ms(const uint32_t ms) {
    ::sleep_ms(ms);
}

AlarmId add_alarm_at_us(
    const uint64_t absolute_time_us,
    AlarmCallback callback,
    void* const user_data,
    const bool fire_if_past
) {
    if (callback == nullptr) {
        return 0;
    }
    return alarm_pool_add_alarm_at(
        alarm_pool_get_default(),
        from_us_since_boot(absolute_time_us),
        reinterpret_cast<alarm_callback_t>(callback),
        user_data,
        fire_if_past
    );
}

bool cancel_alarm(const AlarmId id) {
    if (id <= 0) {
        return false;
    }
    return alarm_pool_cancel_alarm(alarm_pool_get_default(), id);
}

}  // namespace prf::hal::time
