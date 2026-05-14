add_executable(packetrf_fw)

pico_set_program_name(packetrf_fw "packetrf_fw")
pico_set_program_version(packetrf_fw "0.1.0")

include("${CMAKE_SOURCE_DIR}/cmake/tinycbor.cmake")
prf_ensure_tinycbor_target()

set(PRF_CONTROL_ON_UART OFF CACHE BOOL
    "Route control to UART and logs to USB instead of the default UART logs and reserved USB control CDC")

if (PRF_CONTROL_ON_UART)
    set(FW_STDIO_UART_ENABLED_VALUE 0)
    set(FW_STDIO_USB_ENABLED_VALUE 1)
else()
    set(FW_STDIO_UART_ENABLED_VALUE 1)
    set(FW_STDIO_USB_ENABLED_VALUE 0)
endif()

pico_enable_stdio_uart(packetrf_fw ${FW_STDIO_UART_ENABLED_VALUE})
pico_enable_stdio_usb(packetrf_fw ${FW_STDIO_USB_ENABLED_VALUE})

if (FW_ENABLE_FREERTOS)
    set(FW_ENABLE_FREERTOS_VALUE 1)
else()
    set(FW_ENABLE_FREERTOS_VALUE 0)
endif()

if (PICO_BOARD STREQUAL "uartcz_rf_baseboard_reva")
    set(APP_HAS_BOOTSTRAP_LEDS_VALUE 1)
else()
    set(APP_HAS_BOOTSTRAP_LEDS_VALUE 0)
endif()

set(PRF_CONTROL_SCHEMA_ID_OVERRIDE "" CACHE STRING "Optional explicit 64-bit schema id hex (without 0x prefix)")
set(FW_CONTROL_SCHEMA_ID_HEX "0000000000000000")
if (NOT PRF_CONTROL_SCHEMA_ID_OVERRIDE STREQUAL "")
    set(FW_CONTROL_SCHEMA_ID_HEX "${PRF_CONTROL_SCHEMA_ID_OVERRIDE}")
else()
    find_program(FW_GIT_EXECUTABLE git)
    if (FW_GIT_EXECUTABLE)
        execute_process(
            COMMAND "${FW_GIT_EXECUTABLE}" rev-parse --verify HEAD
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            RESULT_VARIABLE FW_SCHEMA_GIT_RC
            OUTPUT_VARIABLE FW_SCHEMA_GIT_SHA
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )
        if (FW_SCHEMA_GIT_RC EQUAL 0)
            string(SUBSTRING "${FW_SCHEMA_GIT_SHA}" 0 16 FW_CONTROL_SCHEMA_ID_HEX)
        endif()
    endif()
endif()
string(TOUPPER "${FW_CONTROL_SCHEMA_ID_HEX}" FW_CONTROL_SCHEMA_ID_HEX)
string(LENGTH "${FW_CONTROL_SCHEMA_ID_HEX}" FW_CONTROL_SCHEMA_ID_HEX_LEN)
if (NOT FW_CONTROL_SCHEMA_ID_HEX MATCHES "^[0-9A-F]+$" OR NOT FW_CONTROL_SCHEMA_ID_HEX_LEN EQUAL 16)
    message(FATAL_ERROR "Invalid schema id hex '${FW_CONTROL_SCHEMA_ID_HEX}'. Expected exactly 16 hex chars.")
endif()
message(STATUS "Control schema id (64-bit): 0x${FW_CONTROL_SCHEMA_ID_HEX}")

target_compile_definitions(packetrf_fw
    PRIVATE
        FW_ENABLE_FREERTOS=${FW_ENABLE_FREERTOS_VALUE}
        FW_FREERTOS_HEAP_SIZE_BYTES=${FW_FREERTOS_HEAP_SIZE_BYTES}
        configNUMBER_OF_CORES=${FW_FREERTOS_CORES}
        PRF_CONTROL_ON_UART=$<IF:$<BOOL:${PRF_CONTROL_ON_UART}>,1,0>
        FW_STDIO_UART_ENABLED=${FW_STDIO_UART_ENABLED_VALUE}
        FW_STDIO_USB_ENABLED=${FW_STDIO_USB_ENABLED_VALUE}
        APP_HAS_BOOTSTRAP_LEDS=${APP_HAS_BOOTSTRAP_LEDS_VALUE}
        PRF_CONTROL_SCHEMA_ID=0x${FW_CONTROL_SCHEMA_ID_HEX}ULL
)

target_link_libraries(packetrf_fw
    PRIVATE
        pico_stdlib
        hardware_gpio
        hardware_spi
        prf::tinycbor
)

if (FW_ENABLE_FREERTOS)
    target_link_libraries(packetrf_fw
        PRIVATE
            FreeRTOS-Kernel-Heap4
    )
endif()

target_include_directories(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
)

add_subdirectory(freertos)
add_subdirectory(hal)
add_subdirectory(cbor)
add_subdirectory(cose)
add_subdirectory(crypto)
add_subdirectory(coap)
add_subdirectory(control)
add_subdirectory(serial)
add_subdirectory(system)
add_subdirectory(net)
add_subdirectory(logger)
add_subdirectory(config)
add_subdirectory(npr)
add_subdirectory(pr)

target_compile_options(packetrf_fw
    PRIVATE
        # Keep diagnostics from system include trees out of the build log.
        # This helps with SDK/RTOS vendor headers included by our sources,
        # while preserving strict warnings for our own code.
        $<$<COMPILE_LANGUAGE:C>:-Wno-system-headers>
        $<$<COMPILE_LANGUAGE:CXX>:-Wno-system-headers>
        $<$<COMPILE_LANGUAGE:CXX>:-Wall>
        $<$<COMPILE_LANGUAGE:CXX>:-Wextra>
        $<$<COMPILE_LANGUAGE:CXX>:-Wpedantic>
)

if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND FW_DEBUG_RELEASE_OPTIMIZATION)
    target_compile_options(packetrf_fw
        PRIVATE
            $<$<COMPILE_LANGUAGE:C>:-O3>
            $<$<COMPILE_LANGUAGE:CXX>:-O3>
    )
endif()

function(packetrf_mark_external_includes_as_system target)
    # Mark selected vendor include roots as SYSTEM so compiler diagnostics are
    # attributed to our code first, not to third-party headers we do not own.
    foreach(include_dir IN LISTS ARGN)
        if (EXISTS "${include_dir}")
            target_include_directories(${target} SYSTEM PRIVATE "${include_dir}")
        endif()
    endforeach()
endfunction()

function(packetrf_silence_third_party_sources target)
    # Some third-party sources are compiled directly into our firmware target
    # instead of coming from prebuilt libraries. Silence warnings for those
    # translation units only; keep strict diagnostics enabled for PacketRF code.
    get_target_property(target_sources ${target} SOURCES)
    if (NOT target_sources)
        return()
    endif()

    foreach(source_file IN LISTS target_sources)
        if (NOT IS_ABSOLUTE "${source_file}")
            get_filename_component(source_file "${source_file}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        endif()
        if (source_file MATCHES "/third_party/")
            set_source_files_properties("${source_file}" PROPERTIES COMPILE_OPTIONS "-w")
        endif()
    endforeach()
endfunction()

# Apply the vendor-header/source policy after all module subdirectories have
# registered their sources and include paths on `packetrf_fw`.
packetrf_mark_external_includes_as_system(packetrf_fw
    "${FREERTOS_KERNEL_PATH}/include"
    "${FREERTOS_RP_PORT_DIR}/include"
    "${CMAKE_SOURCE_DIR}/third_party/monocypher/src"
    "${CMAKE_SOURCE_DIR}/third_party/monocypher/src/optional"
    "${CMAKE_SOURCE_DIR}/third_party/littlefs"
)

packetrf_silence_third_party_sources(packetrf_fw)

pico_add_extra_outputs(packetrf_fw)

set(FW_FIRMWARE_REPORT_SCRIPT "${CMAKE_SOURCE_DIR}/tools/firmware-report.sh")
set(FW_FIRMWARE_REPORT_PATH "${CMAKE_CURRENT_BINARY_DIR}/packetrf_fw-report.txt")
set(FW_FIRMWARE_RAM_REPORT_SCRIPT "${CMAKE_SOURCE_DIR}/tools/firmware-ram-report.py")
set(FW_FIRMWARE_RAM_REPORT_PATH "${CMAKE_CURRENT_BINARY_DIR}/packetrf_fw-ram-report.txt")
set(FW_FIRMWARE_REPORT_VARIANT "${PICO_BOARD}-${CMAKE_BUILD_TYPE}")

add_custom_command(
    TARGET packetrf_fw
    POST_BUILD
    COMMAND "${FW_FIRMWARE_REPORT_SCRIPT}"
        --elf "$<TARGET_FILE:packetrf_fw>"
        --bin "${CMAKE_CURRENT_BINARY_DIR}/packetrf_fw.bin"
        --variant "${FW_FIRMWARE_REPORT_VARIANT}"
        --flash-limit "${PICO_FLASH_SIZE_BYTES}"
        --ram-limit "${FW_RAM_SIZE_BYTES}"
        --output "${FW_FIRMWARE_REPORT_PATH}"
    USES_TERMINAL
    COMMENT "Reporting firmware flash and RAM usage"
)

add_custom_target(firmware-report
    COMMAND "${FW_FIRMWARE_REPORT_SCRIPT}"
        --elf "$<TARGET_FILE:packetrf_fw>"
        --bin "${CMAKE_CURRENT_BINARY_DIR}/packetrf_fw.bin"
        --variant "${FW_FIRMWARE_REPORT_VARIANT}"
        --flash-limit "${PICO_FLASH_SIZE_BYTES}"
        --ram-limit "${FW_RAM_SIZE_BYTES}"
        --output "${FW_FIRMWARE_REPORT_PATH}"
    DEPENDS packetrf_fw
    USES_TERMINAL
    COMMENT "Printing firmware flash and RAM usage report"
)

find_program(PICOTOOL_EXECUTABLE picotool)
if (PICOTOOL_EXECUTABLE)
    set(FW_PICOTOOL_SERIAL "" CACHE STRING "Optional picotool device serial/chipid selector passed as --ser for flash targets")
    set(_fw_picotool_device_args)
    if (NOT FW_PICOTOOL_SERIAL STREQUAL "")
        list(APPEND _fw_picotool_device_args --ser "${FW_PICOTOOL_SERIAL}")
    endif()

    add_custom_target(flash
        COMMAND ${PICOTOOL_EXECUTABLE} load -x $<TARGET_FILE:packetrf_fw> ${_fw_picotool_device_args} -f
        DEPENDS packetrf_fw
        USES_TERMINAL
        COMMENT "Flashing packetrf_fw via picotool"
    )
else()
    message(STATUS "picotool not found, flash targets will not be available")
endif()

set(FW_MONITOR_PORT "" CACHE STRING "Serial port for monitor target (e.g. /dev/ttyACM0 or COM5)")
set(FW_MONITOR_BAUD "115200" CACHE STRING "Serial baud rate used by monitor target")

if (FW_MONITOR_PORT STREQUAL "")
    if (DEFINED ENV{FW_MONITOR_PORT} AND NOT "$ENV{FW_MONITOR_PORT}" STREQUAL "")
        set(FW_MONITOR_PORT "$ENV{FW_MONITOR_PORT}")
    elseif (UNIX)
        set(FW_MONITOR_PORT "/dev/ttyACM0")
    endif()
endif()

find_program(TIO_EXECUTABLE tio)
find_program(PICOCOM_EXECUTABLE picocom)
find_program(SCREEN_EXECUTABLE screen)
find_program(STTY_EXECUTABLE stty)
find_program(CAT_EXECUTABLE cat)
find_package(Python3 COMPONENTS Interpreter QUIET)

if (Python3_Interpreter_FOUND)
    add_custom_target(firmware-ram-report
        COMMAND ${Python3_EXECUTABLE} "${FW_FIRMWARE_RAM_REPORT_SCRIPT}"
            --elf "$<TARGET_FILE:packetrf_fw>"
            --repo-root "${CMAKE_SOURCE_DIR}"
            --output "${FW_FIRMWARE_RAM_REPORT_PATH}"
        DEPENDS packetrf_fw
        USES_TERMINAL
        COMMENT "Printing detailed firmware RAM usage report"
    )
else()
    message(STATUS "Python3 not found, firmware-ram-report target will not be available")
endif()

set(HAVE_PYSERIAL_MINITERM FALSE)
if (Python3_Interpreter_FOUND)
    execute_process(
        COMMAND ${Python3_EXECUTABLE} -c "import serial.tools.miniterm"
        RESULT_VARIABLE PYTHON_SERIAL_IMPORT_RESULT
        OUTPUT_QUIET
        ERROR_QUIET
    )
    if (PYTHON_SERIAL_IMPORT_RESULT EQUAL 0)
        set(HAVE_PYSERIAL_MINITERM TRUE)
    endif()
endif()

if (TIO_EXECUTABLE)
    add_custom_target(monitor
        COMMAND ${TIO_EXECUTABLE} -b ${FW_MONITOR_BAUD} ${FW_MONITOR_PORT}
        USES_TERMINAL
        COMMENT "Opening serial monitor via tio on ${FW_MONITOR_PORT}"
    )
elseif (PICOCOM_EXECUTABLE)
    add_custom_target(monitor
        COMMAND ${PICOCOM_EXECUTABLE} -b ${FW_MONITOR_BAUD} ${FW_MONITOR_PORT}
        USES_TERMINAL
        COMMENT "Opening serial monitor via picocom on ${FW_MONITOR_PORT}"
    )
elseif (SCREEN_EXECUTABLE)
    add_custom_target(monitor
        COMMAND ${SCREEN_EXECUTABLE} ${FW_MONITOR_PORT} ${FW_MONITOR_BAUD}
        USES_TERMINAL
        COMMENT "Opening serial monitor via screen on ${FW_MONITOR_PORT}"
    )
elseif (HAVE_PYSERIAL_MINITERM)
    add_custom_target(monitor
        COMMAND ${Python3_EXECUTABLE} -m serial.tools.miniterm ${FW_MONITOR_PORT} ${FW_MONITOR_BAUD}
        USES_TERMINAL
        COMMENT "Opening serial monitor via pyserial miniterm on ${FW_MONITOR_PORT}"
    )
elseif (UNIX AND STTY_EXECUTABLE AND CAT_EXECUTABLE)
    add_custom_target(monitor
        COMMAND ${CMAKE_COMMAND} -E echo "Opening serial monitor via stty/cat on ${FW_MONITOR_PORT}"
        COMMAND ${STTY_EXECUTABLE} -F ${FW_MONITOR_PORT} ${FW_MONITOR_BAUD} -echo -icanon min 1 time 0
        COMMAND ${CAT_EXECUTABLE} ${FW_MONITOR_PORT}
        USES_TERMINAL
        COMMENT "Opening serial monitor via POSIX fallback on ${FW_MONITOR_PORT}"
    )
else()
    message(STATUS "No monitor tool found (tio/picocom/screen/pyserial-miniterm/POSIX stty+cat). 'monitor' target will not be available.")
endif()

add_custom_target(config
    COMMAND ${CMAKE_COMMAND} -N -LAH ${CMAKE_BINARY_DIR}
    USES_TERMINAL
    COMMENT "Listing CMake cache variables and their values"
)
