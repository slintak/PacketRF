if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.21)
    project(npr_net_tests CXX)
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

add_library(npr_net_unit_core STATIC
    "${SRC_DIR}/cbor/cbor.cpp"
    "${SRC_DIR}/config/config_store.cpp"
    "${SRC_DIR}/config/unix_file_backend.cpp"
    "${SRC_DIR}/net/dhcps/dhcp_server.cpp"
    "${SRC_DIR}/net/dhcps/dhcp_server_config.cpp"
    "${SRC_DIR}/net/dhcps/dhcp_wire.cpp"
    "${SRC_DIR}/net/eth/arp_event.cpp"
    "${SRC_DIR}/net/eth/dhcp_binding_registry.cpp"
    "${SRC_DIR}/net/interface_config.cpp"
    "${SRC_DIR}/net/network_config_provider.cpp"
    "${SRC_DIR}/net/network_runtime_registry.cpp"
    "${SRC_DIR}/net/network_task_runner_logic.cpp"
    "${SRC_DIR}/net/parp/config.cpp"
    "${SRC_DIR}/net/parp/policy.cpp"
    "${SRC_DIR}/net/parp/arp_reply.cpp"
    "${SRC_DIR}/net/parp/ipv4_subnet.cpp"
    "${SRC_DIR}/net/parp/runtime.cpp"
    "${SRC_DIR}/net/parp/resolver.cpp"
    "${SRC_DIR}/net/parp/route_policy_builder.cpp"
    "${SRC_DIR}/net/pool/pool_config.cpp"
    "${SRC_DIR}/net/pool/pool_types.cpp"
    "${SRC_DIR}/net/pool/pool_manager.cpp"
    "${SRC_DIR}/net/routing_config.cpp"
)

target_include_directories(npr_net_unit_core
    PUBLIC
        "${SRC_DIR}"
)

target_compile_definitions(npr_net_unit_core
    PUBLIC
        CONFIG_ENABLE_UNIX_FILE_BACKEND=1
)

target_compile_options(npr_net_unit_core
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

target_link_libraries(npr_net_unit_core
    PUBLIC
        prf::tinycbor
)

add_executable(npr_net_unit_tests
    test_interface_config.cpp
    test_dhcp_server_config.cpp
    test_dhcp_server.cpp
    test_dhcp_wire.cpp
    test_network_config_provider.cpp
    test_network_runtime_registry.cpp
    test_network_task_runner_logic.cpp
    test_eth_arp_event.cpp
    test_eth_dhcp_binding_registry.cpp
    test_eth_device_contract.cpp
    test_pool_config.cpp
    test_pool_manager.cpp
    test_parp.cpp
    test_parp_ipv4_subnet.cpp
    test_parp_route_policy_builder.cpp
    "${REPO_ROOT}/tests/test_support_logger_stub.cpp"
)

target_link_libraries(npr_net_unit_tests
    PRIVATE
        npr_net_unit_core
        Catch2::Catch2WithMain
)

target_compile_options(npr_net_unit_tests
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

catch_discover_tests(
    npr_net_unit_tests
    TEST_PREFIX "net."
)
