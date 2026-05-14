if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.21)
    project(npr_cbor_tests CXX C)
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

add_executable(npr_cbor_unit_tests
    test_cbor.cpp
    "${REPO_ROOT}/tests/tinycbor_test_utils.cpp"
)

target_include_directories(npr_cbor_unit_tests
    PRIVATE
        "${SRC_DIR}"
        "${REPO_ROOT}/tests"
)

target_link_libraries(npr_cbor_unit_tests
    PRIVATE
        Catch2::Catch2WithMain
        prf::tinycbor
)

target_compile_options(npr_cbor_unit_tests
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

catch_discover_tests(
    npr_cbor_unit_tests
    TEST_PREFIX "cbor."
)
