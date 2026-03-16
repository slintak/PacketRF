#pragma once

#include <cstdint>

namespace prf::hal::time {

using AlarmId = int32_t;
using AlarmCallback = int64_t (*)(AlarmId id, void* user_data);

uint64_t now_us();
uint32_t now_ms();
void sleep_us(uint32_t us);
void sleep_ms(uint32_t ms);

AlarmId add_alarm_at_us(uint64_t absolute_time_us, AlarmCallback callback, void* user_data, bool fire_if_past);
bool cancel_alarm(AlarmId id);

}  // namespace prf::hal::time
