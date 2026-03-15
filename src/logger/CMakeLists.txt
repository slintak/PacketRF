set(LOG_LEVEL "INFO" CACHE STRING "Compile-time log level (DEBUG, INFO, WARNING, ERROR)")
set_property(CACHE LOG_LEVEL PROPERTY STRINGS DEBUG INFO WARNING ERROR)
string(TOUPPER "${LOG_LEVEL}" LOG_LEVEL_UPPER)

if (LOG_LEVEL_UPPER STREQUAL "DEBUG")
    set(LOG_LEVEL_VALUE 0)
elseif (LOG_LEVEL_UPPER STREQUAL "INFO")
    set(LOG_LEVEL_VALUE 1)
elseif (LOG_LEVEL_UPPER STREQUAL "WARNING")
    set(LOG_LEVEL_VALUE 2)
elseif (LOG_LEVEL_UPPER STREQUAL "ERROR")
    set(LOG_LEVEL_VALUE 3)
else()
    message(FATAL_ERROR "Invalid LOG_LEVEL='${LOG_LEVEL}'. Use DEBUG, INFO, WARNING, or ERROR.")
endif()

set(LOG_STDIO_ENABLED_VALUE 1)
set(LOG_USB_CDC_ENABLED_VALUE 0)

if ((NOT PRF_CONTROL_ON_UART) AND NET_PPPOS_DUAL_CDC)
    message(FATAL_ERROR
        "PRF_CONTROL_ON_UART=OFF conflicts with NET_PPPOS_DUAL_CDC: "
        "USB CDC is reserved for control in this mode and cannot also carry PPP debug/log traffic."
    )
endif()

if (NET_ENABLE_PPPOS)
    # In PPP mode prefer dedicated CDC0 backend.
    set(LOG_STDIO_ENABLED_VALUE 0)
    if (NET_PPPOS_DUAL_CDC)
        set(LOG_USB_CDC_ENABLED_VALUE 1)
        # Keep stdio fallback enabled in dual-CDC mode to preserve compatibility with host tools.
        set(LOG_STDIO_ENABLED_VALUE 1)
    endif()
endif()

target_compile_definitions(packetrf_fw
    PRIVATE
        LOG_LEVEL_VALUE=${LOG_LEVEL_VALUE}
        LOG_STDIO_ENABLED=${LOG_STDIO_ENABLED_VALUE}
        LOG_USB_CDC_ENABLED=${LOG_USB_CDC_ENABLED_VALUE}
        LOG_USB_CDC_INTERFACE=0
)

target_sources(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/logger.cpp
)
