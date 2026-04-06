#include <cstdarg>
#include <cstdint>

namespace prf::hal::time {

uint64_t now_ms() {
    return 0u;
}

}  // namespace prf::hal::time

namespace prf::log {

void info(const char*, ...) {}
void warning(const char*, ...) {}

}  // namespace prf::log
