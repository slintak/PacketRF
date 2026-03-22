#include <catch2/catch_test_macros.hpp>

#include "config/pico_littlefs_backend.hpp"

TEST_CASE("littlefs.backend_options_enable_format_on_mount_failure_by_default") {
    const prf::config::PicoLittleFsConfigBackend::Options options{};
    CHECK(options.format_if_mount_fails);
}
