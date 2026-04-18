if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.21)
    project(pr_pr_tests CXX)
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

add_executable(pr_pr_unit_tests
    test_afsk_decoder.cpp
    test_afsk_vectors.cpp
    test_afsk_channel_impairments.cpp
    test_ax25_fcs.cpp
    test_ax25_decoder.cpp
    test_ax25_parser.cpp
    test_hdlc_decoder.cpp
    test_rx_pipeline.cpp
    "${SRC_DIR}/pr/afsk/bit_buffer.cpp"
    "${SRC_DIR}/pr/afsk/decoder.cpp"
    "${SRC_DIR}/pr/ax25/fcs.cpp"
    "${SRC_DIR}/pr/ax25/frame_decoder.cpp"
    "${SRC_DIR}/pr/ax25/parser.cpp"
    "${SRC_DIR}/pr/hdlc/decoder.cpp"
    "${SRC_DIR}/pr/rx_pipeline.cpp"
)

target_include_directories(pr_pr_unit_tests
    PRIVATE
        "${SRC_DIR}"
)

target_compile_options(pr_pr_unit_tests
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

if (DEFINED FW_PACKET_RADIO_VECTORS_DIR)
    target_compile_definitions(pr_pr_unit_tests
        PRIVATE
            FW_PACKET_RADIO_VECTORS_DIR="${FW_PACKET_RADIO_VECTORS_DIR}"
    )
endif()

if (TARGET packet_radio_vectors_testdata)
    add_dependencies(pr_pr_unit_tests packet_radio_vectors_testdata)
endif()

target_link_libraries(pr_pr_unit_tests
    PRIVATE
        Catch2::Catch2WithMain
)

catch_discover_tests(
    pr_pr_unit_tests
    TEST_PREFIX "pr."
)
