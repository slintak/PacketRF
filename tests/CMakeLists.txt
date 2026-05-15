if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.21)
    project(packetrf_host_tests CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_EXTENSIONS OFF)
    include(CTest)
    enable_testing()
endif()

set(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
set(FW_TESTDATA_DIR "${CMAKE_BINARY_DIR}/testdata")
set(FW_PACKET_RADIO_VECTORS_ARCHIVE "${REPO_ROOT}/tests/testdata/packet_radio_vectors.tar.gz")
set(FW_PACKET_RADIO_VECTORS_DIR "${FW_TESTDATA_DIR}/packet_radio_vectors")
set(FW_PACKET_RADIO_VECTORS_STAMP "${FW_TESTDATA_DIR}/.packet_radio_vectors_extracted.stamp")
set(FW_LEGACY_AX25_VECTORS_DIR "${FW_TESTDATA_DIR}/ax25_vectors")
set(FW_LEGACY_AX25_VECTORS_STAMP "${FW_TESTDATA_DIR}/.ax25_vectors_extracted.stamp")

if (EXISTS "${FW_PACKET_RADIO_VECTORS_ARCHIVE}")
    add_custom_command(
        OUTPUT "${FW_PACKET_RADIO_VECTORS_STAMP}"
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${FW_PACKET_RADIO_VECTORS_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${FW_LEGACY_AX25_VECTORS_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E rm -f "${FW_LEGACY_AX25_VECTORS_STAMP}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${FW_TESTDATA_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E tar xzf "${FW_PACKET_RADIO_VECTORS_ARCHIVE}"
        COMMAND "${CMAKE_COMMAND}" -E touch "${FW_PACKET_RADIO_VECTORS_STAMP}"
        DEPENDS "${FW_PACKET_RADIO_VECTORS_ARCHIVE}"
        WORKING_DIRECTORY "${FW_TESTDATA_DIR}"
        COMMENT "Extracting packet radio golden vectors"
        VERBATIM
    )
    add_custom_target(packet_radio_vectors_testdata DEPENDS "${FW_PACKET_RADIO_VECTORS_STAMP}")
else()
    message(STATUS "Packet radio testdata archive not found: ${FW_PACKET_RADIO_VECTORS_ARCHIVE}")
endif()

if (NOT TARGET Catch2::Catch2WithMain)
    add_subdirectory("${REPO_ROOT}/third_party/Catch2" "third_party_catch2")
endif()

function(fw_add_component_tests component_name)
    set(component_tests_dir "${REPO_ROOT}/src/${component_name}/tests")
    if (NOT EXISTS "${component_tests_dir}/CMakeLists.txt")
        return()
    endif()
    add_subdirectory("${component_tests_dir}" "component_${component_name}_tests")
endfunction()

# Auto-pick all components that expose src/<component>/tests/CMakeLists.txt.
file(GLOB _src_components RELATIVE "${REPO_ROOT}/src" "${REPO_ROOT}/src/*")
foreach (_component IN LISTS _src_components)
    if (IS_DIRECTORY "${REPO_ROOT}/src/${_component}")
        fw_add_component_tests("${_component}")
    endif()
endforeach()

if (EXISTS "${CMAKE_CURRENT_LIST_DIR}/cbor/CMakeLists.txt")
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/cbor" "component_cbor_tests")
endif()
