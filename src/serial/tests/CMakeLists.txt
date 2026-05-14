if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.21)
    project(prf_serial_tests CXX)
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

add_executable(prf_serial_unit_tests
    test_control_service.cpp
    test_stubs.cpp
    "${REPO_ROOT}/tests/tinycbor_test_utils.cpp"
    "${SRC_DIR}/serial/control_protocol.cpp"
    "${SRC_DIR}/serial/control_service.cpp"
    "${SRC_DIR}/control/default_commands.cpp"
    "${SRC_DIR}/control/dispatcher.cpp"
    "${SRC_DIR}/control/errors.cpp"
    "${SRC_DIR}/control/exchange_service.cpp"
    "${SRC_DIR}/control/registry.cpp"
    "${SRC_DIR}/control/response_writer.cpp"
    "${SRC_DIR}/control/schema.cpp"
    "${SRC_DIR}/control/protocol/message_decoder.cpp"
    "${SRC_DIR}/cose/cose.cpp"
    "${SRC_DIR}/crypto/ed25519.cpp"
    "${SRC_DIR}/cbor/cbor.cpp"
    "${REPO_ROOT}/third_party/monocypher/src/monocypher.c"
    "${REPO_ROOT}/third_party/monocypher/src/optional/monocypher-ed25519.c"
)

target_include_directories(prf_serial_unit_tests
    PRIVATE
        "${SRC_DIR}"
        "${REPO_ROOT}/tests"
        "${REPO_ROOT}/third_party/monocypher/src"
        "${REPO_ROOT}/third_party/monocypher/src/optional"
)

target_link_libraries(prf_serial_unit_tests
    PRIVATE
        Catch2::Catch2WithMain
        prf::tinycbor
)

target_compile_options(prf_serial_unit_tests
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

catch_discover_tests(
    prf_serial_unit_tests
    TEST_PREFIX "serial."
)
