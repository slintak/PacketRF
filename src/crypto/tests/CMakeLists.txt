if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.21)
    project(npr_crypto_tests CXX C)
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

add_executable(npr_crypto_unit_tests
    test_ed25519.cpp
    test_device_key_store.cpp
    test_keyring_store.cpp
    "${SRC_DIR}/crypto/ed25519.cpp"
    "${SRC_DIR}/crypto/device_key_store.cpp"
    "${SRC_DIR}/crypto/keyring_store.cpp"
    "${REPO_ROOT}/third_party/monocypher/src/monocypher.c"
    "${REPO_ROOT}/third_party/monocypher/src/optional/monocypher-ed25519.c"
)

target_include_directories(npr_crypto_unit_tests
    PRIVATE
        "${SRC_DIR}"
        "${REPO_ROOT}/third_party/monocypher/src"
        "${REPO_ROOT}/third_party/monocypher/src/optional"
)

target_link_libraries(npr_crypto_unit_tests
    PRIVATE
        Catch2::Catch2WithMain
        prf::tinycbor
)

target_compile_options(npr_crypto_unit_tests
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

catch_discover_tests(
    npr_crypto_unit_tests
    TEST_PREFIX "crypto."
)
