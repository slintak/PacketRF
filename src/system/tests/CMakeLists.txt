if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.21)
    project(npr_system_tests CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_EXTENSIONS OFF)
    include(CTest)
    enable_testing()
endif()

set(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(SRC_DIR "${REPO_ROOT}/src")

if (NOT TARGET Catch2::Catch2WithMain)
    add_subdirectory("${REPO_ROOT}/third_party/Catch2" "${CMAKE_CURRENT_BINARY_DIR}/third_party_catch2")
endif()

list(APPEND CMAKE_MODULE_PATH "${REPO_ROOT}/third_party/Catch2/extras")
include(Catch)

add_library(npr_system_unit_core STATIC
    "${SRC_DIR}/system/task_health.cpp"
)

target_include_directories(npr_system_unit_core
    PUBLIC
        "${SRC_DIR}"
)

target_compile_options(npr_system_unit_core
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

add_executable(npr_system_unit_tests
    test_task_health.cpp
)

target_link_libraries(npr_system_unit_tests
    PRIVATE
        npr_system_unit_core
        Catch2::Catch2WithMain
)

target_compile_options(npr_system_unit_tests
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

catch_discover_tests(
    npr_system_unit_tests
    TEST_PREFIX "system."
)
