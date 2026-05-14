if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.21)
    project(npr_control_tests CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_EXTENSIONS OFF)
    include(CTest)
    enable_testing()
endif()

set(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(SRC_DIR "${REPO_ROOT}/src")

enable_language(C)

if (NOT TARGET Catch2::Catch2WithMain)
    add_subdirectory("${REPO_ROOT}/third_party/Catch2" "${CMAKE_CURRENT_BINARY_DIR}/third_party_catch2")
endif()

list(APPEND CMAKE_MODULE_PATH "${REPO_ROOT}/third_party/Catch2/extras")
include(Catch)

if (NOT TARGET prf_tinycbor)
    set(PRF_TINYCBOR_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/tinycbor-generated")
    file(MAKE_DIRECTORY "${PRF_TINYCBOR_GEN_DIR}")
    file(WRITE "${PRF_TINYCBOR_GEN_DIR}/tinycbor-export.h" "#ifndef CBOR_API\n#define CBOR_API\n#endif\n")
    file(WRITE "${PRF_TINYCBOR_GEN_DIR}/tinycbor-version.h" "#define TINYCBOR_VERSION_MAJOR 7\n#define TINYCBOR_VERSION_MINOR 0\n#define TINYCBOR_VERSION_PATCH 0\n")

    add_library(prf_tinycbor STATIC
        "${REPO_ROOT}/third_party/tinycbor/src/cborencoder.c"
        "${REPO_ROOT}/third_party/tinycbor/src/cborencoder_close_container_checked.c"
        "${REPO_ROOT}/third_party/tinycbor/src/cborencoder_float.c"
        "${REPO_ROOT}/third_party/tinycbor/src/cborerrorstrings.c"
        "${REPO_ROOT}/third_party/tinycbor/src/cborparser.c"
        "${REPO_ROOT}/third_party/tinycbor/src/cborparser_dup_string.c"
        "${REPO_ROOT}/third_party/tinycbor/src/cborparser_float.c"
        "${REPO_ROOT}/third_party/tinycbor/src/cborvalidation.c"
    )
    add_library(prf::tinycbor ALIAS prf_tinycbor)
    target_include_directories(prf_tinycbor SYSTEM PUBLIC
        "${REPO_ROOT}/third_party/tinycbor/src"
        "${PRF_TINYCBOR_GEN_DIR}"
    )
    target_compile_features(prf_tinycbor PUBLIC c_std_11)
    target_compile_options(prf_tinycbor PRIVATE -w)
endif()

add_executable(npr_control_unit_tests
    test_control_exchange.cpp
    test_control_interface_commands.cpp
    test_control_interface_interfaces.cpp
    test_control_interface_coap.cpp
    test_control_heap_guard.cpp
    test_dhcp_server_control_commands.cpp
    test_pool_control_commands.cpp
    test_control_helpers.cpp
    test_control_fuzz_like.cpp
    test_response_writer_wire.cpp
    test_control_schema.cpp
    test_message_decoder.cpp
    test_eth_control_commands.cpp
    test_pppos_interface_stats_provider.cpp
    test_usb_interface_stats_provider.cpp
    test_platform_stubs.cpp
    "${REPO_ROOT}/tests/tinycbor_test_utils.cpp"
    "${REPO_ROOT}/tests/test_support_logger_stub.cpp"
    "${SRC_DIR}/control/default_commands.cpp"
    "${SRC_DIR}/control/dispatcher.cpp"
    "${SRC_DIR}/control/errors.cpp"
    "${SRC_DIR}/control/exchange_service.cpp"
    "${SRC_DIR}/control/interface_list_commands.cpp"
    "${SRC_DIR}/control/registry.cpp"
    "${SRC_DIR}/control/response_writer.cpp"
    "${SRC_DIR}/control/schema.cpp"
    "${SRC_DIR}/control/protocol/message_decoder.cpp"
    "${SRC_DIR}/cose/cose.cpp"
    "${SRC_DIR}/crypto/control_commands.cpp"
    "${SRC_DIR}/crypto/ed25519.cpp"
    "${SRC_DIR}/npr/config.cpp"
    "${SRC_DIR}/npr/control/control_commands.cpp"
    "${SRC_DIR}/npr/control/interface_stats_provider.cpp"
    "${SRC_DIR}/net/interface_config.cpp"
    "${SRC_DIR}/net/dhcps/control_commands.cpp"
    "${SRC_DIR}/net/dhcps/dhcp_server.cpp"
    "${SRC_DIR}/net/dhcps/dhcp_server_config.cpp"
    "${SRC_DIR}/net/dhcps/dhcp_wire.cpp"
    "${SRC_DIR}/net/pool/control_commands.cpp"
    "${SRC_DIR}/net/pool/pool_config.cpp"
    "${SRC_DIR}/net/pool/pool_types.cpp"
    "${SRC_DIR}/net/pool/pool_manager.cpp"
    "${SRC_DIR}/net/ppp/pppos_interface_stats_provider.cpp"
    "${SRC_DIR}/net/eth/interface_stats_provider.cpp"
    "${SRC_DIR}/net/usb/control_commands.cpp"
    "${SRC_DIR}/net/usb/interface_stats_provider.cpp"
    "${SRC_DIR}/coap/coap.cpp"
    "${SRC_DIR}/coap/control_interface_service.cpp"
    "${SRC_DIR}/cbor/cbor.cpp"
    "${SRC_DIR}/config/config_store.cpp"
    "${REPO_ROOT}/third_party/monocypher/src/monocypher.c"
    "${REPO_ROOT}/third_party/monocypher/src/optional/monocypher-ed25519.c"
)

target_include_directories(npr_control_unit_tests
    PRIVATE
        "${SRC_DIR}"
        "${REPO_ROOT}/tests"
        "${REPO_ROOT}/third_party/monocypher/src"
        "${REPO_ROOT}/third_party/monocypher/src/optional"
)

target_link_libraries(npr_control_unit_tests
    PRIVATE
        Catch2::Catch2WithMain
        prf::tinycbor
)

target_compile_options(npr_control_unit_tests
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

catch_discover_tests(
    npr_control_unit_tests
    TEST_PREFIX "control."
)
