#pragma once

namespace prf::hal::platform {

void init_stdio();
void idle();
[[noreturn]] void halt_forever();

}  // namespace prf::hal::platform
