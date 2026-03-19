target_sources(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/w5500_device.cpp
        ${CMAKE_CURRENT_LIST_DIR}/w5500_eth_device_adapter.cpp
)

target_link_libraries(packetrf_fw
    PRIVATE
        hardware_pio
        hardware_dma
        hardware_clocks
)
