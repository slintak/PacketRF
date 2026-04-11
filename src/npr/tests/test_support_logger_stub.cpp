#include "logger/logger.hpp"

#include <cstdarg>

namespace prf::log {

void write(const Level /*level*/, const char* /*fmt*/, ...) {}
void debug(const char* /*fmt*/, ...) {}
void info(const char* /*fmt*/, ...) {}
void warning(const char* /*fmt*/, ...) {}
void error(const char* /*fmt*/, ...) {}

}  // namespace prf::log
