cmake_minimum_required(VERSION 3.21)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(FW_HOST_TESTS_ONLY "Configure only host-side tests" OFF)
if (FW_HOST_TESTS_ONLY)
    project(packetrf_host_tests CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_EXTENSIONS OFF)
    include(CTest)
    enable_testing()
    add_subdirectory(tests)
    include(cmake/docs.cmake)
    fw_add_docs_target()
    return()
endif()

set(FW_ENABLE_FREERTOS ON CACHE BOOL "Enable FreeRTOS kernel for networking/runtime tasks" FORCE)
set(FW_FREERTOS_CORES 2 CACHE STRING "Number of FreeRTOS cores to use (1 or 2)")
set(FW_FREERTOS_HEAP_SIZE_BYTES 262144 CACHE STRING "FreeRTOS heap_4 arena size in bytes")
set(FW_RAM_SIZE_BYTES "" CACHE STRING "Target SRAM size used for firmware size reporting")
set(FW_DEBUG_RELEASE_OPTIMIZATION OFF CACHE BOOL "Use release-grade optimization for firmware Debug builds")

if (NOT FW_ENABLE_FREERTOS)
    message(FATAL_ERROR "Firmware requires FreeRTOS; set FW_ENABLE_FREERTOS=ON")
endif()

set(PICO_SDK_PATH "${CMAKE_CURRENT_LIST_DIR}/third_party/pico-sdk")
if (NOT EXISTS "${PICO_SDK_PATH}/external/pico_sdk_import.cmake")
    message(FATAL_ERROR "pico-sdk submodule is missing. Run: git submodule update --init --recursive")
endif()

set(
    FW_LWIP_FORWARD_CHECKSUM_PATCH
    ON
    CACHE BOOL
    "Use build-local patched lwIP source to avoid zeroed checksums in ip4_forward() on npX<->PPPoS routing"
)

if (FW_LWIP_FORWARD_CHECKSUM_PATCH)
    set(FW_LWIP_PATCH_BASE "${CMAKE_BINARY_DIR}/generated")
    set(FW_LWIP_PATCHED_PATH "${FW_LWIP_PATCH_BASE}/lwip")
    set(FW_LWIP_PATCH_STAMP "${FW_LWIP_PATCHED_PATH}/.npr_lwip_patchset_v3")
    set(FW_LWIP_PATCH_FILES
        "${CMAKE_CURRENT_LIST_DIR}/patches/ip4_forward_keep_checksums.patch"
        "${CMAKE_CURRENT_LIST_DIR}/patches/netif_add_respect_explicit_num.patch"
        "${CMAKE_CURRENT_LIST_DIR}/patches/ip4_route_trace_hooks.patch"
    )
    # `ip4_route_trace_hooks.patch` is not trace-only: it also injects
    # forwarding output hook call-sites required by PARP/L3 route override
    # behavior. Verbose UART route/drop logs are controlled separately via
    # NET_LWIP_ROUTING_LOGS (default OFF in non-Debug builds).
    find_program(FW_GIT_EXECUTABLE git)

    foreach(FW_LWIP_PATCH_FILE IN LISTS FW_LWIP_PATCH_FILES)
        if (NOT EXISTS "${FW_LWIP_PATCH_FILE}")
            message(FATAL_ERROR "lwIP patch file missing: ${FW_LWIP_PATCH_FILE}")
        endif()
    endforeach()
    if (NOT FW_GIT_EXECUTABLE)
        message(FATAL_ERROR "git executable not found; cannot apply build-local lwIP patch")
    endif()

    if (NOT EXISTS "${FW_LWIP_PATCH_STAMP}")
        file(REMOVE_RECURSE "${FW_LWIP_PATCHED_PATH}")
        file(MAKE_DIRECTORY "${FW_LWIP_PATCH_BASE}")
        file(COPY "${PICO_SDK_PATH}/lib/lwip" DESTINATION "${FW_LWIP_PATCH_BASE}")
        # The copied lwIP tree may contain submodule .git metadata from pico-sdk.
        # Remove it to ensure git apply treats this as a plain source tree.
        if (EXISTS "${FW_LWIP_PATCHED_PATH}/.git")
            file(REMOVE_RECURSE "${FW_LWIP_PATCHED_PATH}/.git")
        endif()
        foreach(FW_LWIP_PATCH_FILE IN LISTS FW_LWIP_PATCH_FILES)
            execute_process(
                COMMAND "${FW_GIT_EXECUTABLE}" apply --whitespace=nowarn "${FW_LWIP_PATCH_FILE}"
                WORKING_DIRECTORY "${FW_LWIP_PATCHED_PATH}"
                RESULT_VARIABLE FW_LWIP_PATCH_RC
                OUTPUT_VARIABLE FW_LWIP_PATCH_OUT
                ERROR_VARIABLE FW_LWIP_PATCH_ERR
            )
            if (NOT FW_LWIP_PATCH_RC EQUAL 0)
                message(FATAL_ERROR "Failed to apply lwIP build patch (${FW_LWIP_PATCH_FILE})\nstdout:\n${FW_LWIP_PATCH_OUT}\nstderr:\n${FW_LWIP_PATCH_ERR}")
            endif()
        endforeach()
        file(WRITE "${FW_LWIP_PATCH_STAMP}" "patched")
    endif()

    set(PICO_LWIP_PATH "${FW_LWIP_PATCHED_PATH}" CACHE PATH "lwIP source path used by pico-sdk" FORCE)
endif()

if (NOT DEFINED PICO_BOARD)
    set(PICO_BOARD uartcz_rf_baseboard_reva CACHE STRING "Target board")
endif()

if (NOT DEFINED PICO_PLATFORM)
    set(PICO_PLATFORM rp2350 CACHE STRING "Target platform")
endif()

if (NOT DEFINED PICO_NO_PICOTOOL)
    set(PICO_NO_PICOTOOL 1 CACHE BOOL "Disable picotool requirement for offline builds")
endif()

if (FW_RAM_SIZE_BYTES STREQUAL "")
    if (PICO_PLATFORM STREQUAL "rp2040")
        set(FW_RAM_SIZE_BYTES 270336 CACHE STRING "Target SRAM size used for firmware size reporting" FORCE)
    else()
        # RP2350 provides 520 KiB SRAM. Use this as the default reporting limit.
        set(FW_RAM_SIZE_BYTES 532480 CACHE STRING "Target SRAM size used for firmware size reporting" FORCE)
    endif()
endif()

set(PICO_BOARD_HEADER_DIRS "${CMAKE_CURRENT_LIST_DIR}/boards" CACHE STRING "Custom board header directories")

include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)

project(packetrf_fw C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)

include(cmake/docs.cmake)
fw_add_docs_target()

pico_sdk_init()

if (FW_ENABLE_FREERTOS)
    if (NOT FW_FREERTOS_CORES STREQUAL "1" AND NOT FW_FREERTOS_CORES STREQUAL "2")
        message(FATAL_ERROR "FW_FREERTOS_CORES must be 1 or 2, got '${FW_FREERTOS_CORES}'")
    endif()
    if (NOT FW_FREERTOS_HEAP_SIZE_BYTES MATCHES "^[0-9]+$")
        message(FATAL_ERROR "FW_FREERTOS_HEAP_SIZE_BYTES must be a positive integer, got '${FW_FREERTOS_HEAP_SIZE_BYTES}'")
    endif()
    if (FW_FREERTOS_HEAP_SIZE_BYTES LESS 65536)
        message(FATAL_ERROR "FW_FREERTOS_HEAP_SIZE_BYTES must be >= 65536")
    endif()

    set(FREERTOS_KERNEL_PATH "${CMAKE_CURRENT_LIST_DIR}/third_party/FreeRTOS-Kernel" CACHE PATH "Path to FreeRTOS-Kernel")
    set(FREERTOS_CONFIG_FILE_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/src/freertos" CACHE PATH "Path to FreeRTOSConfig.h")

    if (PICO_PLATFORM STREQUAL "rp2040")
        set(FREERTOS_RP_PORT_DIR "${FREERTOS_KERNEL_PATH}/portable/ThirdParty/GCC/RP2040")
    elseif (PICO_PLATFORM STREQUAL "rp2350-riscv")
        set(FREERTOS_RP_PORT_DIR "${FREERTOS_KERNEL_PATH}/portable/ThirdParty/Community-Supported-Ports/GCC/RP2350_RISC-V")
    else()
        set(FREERTOS_RP_PORT_DIR "${FREERTOS_KERNEL_PATH}/portable/ThirdParty/Community-Supported-Ports/GCC/RP2350_ARM_NTZ")
    endif()

    if (NOT EXISTS "${FREERTOS_RP_PORT_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "FreeRTOS Raspberry Pi port not found at ${FREERTOS_RP_PORT_DIR}. Run: git submodule update --init --recursive")
    endif()

    add_subdirectory(${FREERTOS_RP_PORT_DIR} FREERTOS_KERNEL)
endif()

add_subdirectory(src)
add_subdirectory(app)
