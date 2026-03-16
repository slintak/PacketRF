target_sources(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/device_identity.cpp
        ${CMAKE_CURRENT_LIST_DIR}/gpio_irq.cpp
        ${CMAKE_CURRENT_LIST_DIR}/gpio_pin.cpp
        ${CMAKE_CURRENT_LIST_DIR}/random.cpp
        ${CMAKE_CURRENT_LIST_DIR}/time.cpp
        ${CMAKE_CURRENT_LIST_DIR}/spi_bus.cpp
        ${CMAKE_CURRENT_LIST_DIR}/uart_stream_io.cpp
        ${CMAKE_CURRENT_LIST_DIR}/watchdog.cpp
        ${CMAKE_CURRENT_LIST_DIR}/platform.cpp
)

target_link_libraries(packetrf_fw
    PRIVATE
        hardware_uart
)

add_subdirectory(usb)
add_subdirectory(wizchip)
