if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.21)
    project(npr_config_tests CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_EXTENSIONS OFF)
    include(CTest)
    enable_testing()
endif()

set(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(SRC_DIR "${REPO_ROOT}/src")

enable_language(C)
include("${REPO_ROOT}/cmake/tinycbor.cmake")
prf_ensure_tinycbor_target()

if (NOT TARGET Catch2::Catch2WithMain)
    add_subdirectory("${REPO_ROOT}/third_party/Catch2" "${CMAKE_CURRENT_BINARY_DIR}/third_party_catch2")
endif()

list(APPEND CMAKE_MODULE_PATH "${REPO_ROOT}/third_party/Catch2/extras")
include(Catch)

add_library(npr_config_unit_core STATIC
    "${SRC_DIR}/config/config_store.cpp"
    "${SRC_DIR}/config/littlefs_recovery_policy.cpp"
    "${SRC_DIR}/config/unix_file_backend.cpp"
)

target_include_directories(npr_config_unit_core
    PUBLIC
        "${SRC_DIR}"
        "${REPO_ROOT}/third_party/littlefs"
)

target_compile_definitions(npr_config_unit_core
    PUBLIC
        CONFIG_ENABLE_UNIX_FILE_BACKEND=1
)

target_compile_options(npr_config_unit_core
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

target_link_libraries(npr_config_unit_core
    PUBLIC
        prf::tinycbor
)

add_executable(npr_config_unit_tests
    test_config_store.cpp
    test_config_section_table.cpp
    test_littlefs_recovery_policy.cpp
    test_pico_littlefs_backend.cpp
    test_validators.cpp
    "${REPO_ROOT}/tests/tinycbor_test_utils.cpp"
)

target_include_directories(npr_config_unit_tests
    PRIVATE
        "${REPO_ROOT}/tests"
)

target_link_libraries(npr_config_unit_tests
    PRIVATE
        npr_config_unit_core
        Catch2::Catch2WithMain
        prf::tinycbor
)

target_compile_options(npr_config_unit_tests
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

catch_discover_tests(
    npr_config_unit_tests
    TEST_PREFIX "config."
)
