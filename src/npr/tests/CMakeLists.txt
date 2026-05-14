if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.21)
    project(npr_npr_tests CXX)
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

add_library(npr_npr_unit_core STATIC
    "${SRC_DIR}/cbor/cbor.cpp"
    "${SRC_DIR}/coap/coap.cpp"
    "${SRC_DIR}/control/errors.cpp"
    "${SRC_DIR}/control/response_writer.cpp"
    "${SRC_DIR}/npr/config.cpp"
    "${SRC_DIR}/npr/callsign_codec.cpp"
    "${SRC_DIR}/npr/common/frame_codec.cpp"
    "${SRC_DIR}/npr/control/interface_stats_provider.cpp"
    "${SRC_DIR}/npr/stats/npr_stats.cpp"
    "${SRC_DIR}/npr/frames/frame_decoder.cpp"
    "${SRC_DIR}/npr/frames/ipv4_frame.cpp"
    "${SRC_DIR}/npr/frames/null_frame.cpp"
    "${SRC_DIR}/npr/frames/signaling_frame.cpp"
    "${SRC_DIR}/npr/frames/tdma_allocation_frame.cpp"
    "${SRC_DIR}/npr/ipv4/ipv4_segmenter.cpp"
    "${SRC_DIR}/npr/ipv4/ipv4_reassembly.cpp"
    "${SRC_DIR}/npr/mac/mac_engine_factory.cpp"
    "${SRC_DIR}/npr/mac/master_mac_engine.cpp"
    "${SRC_DIR}/npr/mac/slave_connection_fsm.cpp"
    "${SRC_DIR}/npr/mac/slave_mac_engine.cpp"
    "${SRC_DIR}/npr/mac/tdma_sync_state.cpp"
    "${SRC_DIR}/npr/mac/uplink_frame_planner.cpp"
    "${SRC_DIR}/npr/network_config.cpp"
    "${SRC_DIR}/npr/runtime/network_bridge.cpp"
    "${SRC_DIR}/npr/runtime/pool_source_sync.cpp"
    "${SRC_DIR}/npr/phy/radio_profile_registry.cpp"
    "${SRC_DIR}/npr/phy/tdm_slot_timing_controller.cpp"
    "${SRC_DIR}/npr/stats/signaling_client_cache.cpp"
    "${SRC_DIR}/npr/uplink_buffer_state.cpp"
    "${SRC_DIR}/config/config_store.cpp"
    "${SRC_DIR}/config/unix_file_backend.cpp"
    "${SRC_DIR}/net/interface_config.cpp"
    "${SRC_DIR}/net/pool/pool_config.cpp"
    "${SRC_DIR}/net/pool/pool_manager.cpp"
    "${SRC_DIR}/net/pool/pool_types.cpp"
    "${SRC_DIR}/net/routing_config.cpp"
)

target_include_directories(npr_npr_unit_core
    PUBLIC
        "${SRC_DIR}"
        "${REPO_ROOT}/tests"
)

target_compile_definitions(npr_npr_unit_core
    PUBLIC
        CONFIG_ENABLE_UNIX_FILE_BACKEND=1
)

target_compile_options(npr_npr_unit_core
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

target_link_libraries(npr_npr_unit_core
    PUBLIC
        prf::tinycbor
)

add_executable(npr_npr_unit_tests
    test_frame_codec.cpp
    test_ipv4_frame_path.cpp
    test_ipv4_segmenter.cpp
    test_ipv4_reassembly.cpp
    test_callsign_codec.cpp
    test_network_config.cpp
    test_rx_frame_decoder.cpp
    test_protocol_contracts.cpp
    test_config_schema.cpp
    test_network_bridge.cpp
    test_pool_source_sync.cpp
    test_runtime_pool_source_sync.cpp
    test_signaling_client_cache.cpp
    test_signaling_frame.cpp
    test_mac_engine_factory.cpp
    test_master_mac_engine.cpp
    test_slave_mac_engine.cpp
    test_uplink_frame_planner.cpp
    test_slave_connection_fsm.cpp
    test_slot_tx_policy.cpp
    test_tdma_allocation_frame.cpp
    test_tdm_slot_timing_controller.cpp
    test_tdma_sync_state.cpp
    test_uplink_buffer_state.cpp
    test_frame_builders.cpp
    test_interface_stats_provider.cpp
    test_support_logger_stub.cpp
    "${REPO_ROOT}/tests/tinycbor_test_utils.cpp"
)

target_link_libraries(npr_npr_unit_tests
    PRIVATE
        npr_npr_unit_core
        Catch2::Catch2WithMain
        prf::tinycbor
)

target_compile_options(npr_npr_unit_tests
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

catch_discover_tests(
    npr_npr_unit_tests
    TEST_PREFIX "npr."
)
