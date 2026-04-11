set(NPR_RADIO_MODULATION_ID 21 CACHE STRING "NPR modulation profile id (11..14,20..24)")
set(NPR_RADIO_NETWORK_ID 0 CACHE STRING "NPR radio network id (0..15)")
set(NPR_RADIO_TX_POWER 5 CACHE STRING "SI4463 TX power raw value (0..127)")
set(NPR_RADIO_RX_ONLY OFF CACHE BOOL "Disable NPR PHY TX path and run receiver-only diagnostics")
set(NPR_RADIO_FREQ_MHZ "437.000" CACHE STRING "RF center frequency in MHz")
set(NPR_RADIO_FREQ_SHIFT_MHZ "0.000" CACHE STRING "TX shift in MHz (slave uplink)")
set(NPR_RADIO_CALLSIGN "" CACHE STRING "NPR slave callsign (max 15 chars)")
set(NPR_RADIO_REQUESTED_IP_SIZE 2 CACHE STRING "Requested IP pool size for connect request")

if (NPR_RADIO_RX_ONLY)
    set(NPR_RADIO_RX_ONLY_VALUE 1)
else()
    set(NPR_RADIO_RX_ONLY_VALUE 0)
endif()

target_include_directories(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_SOURCE_DIR}
)

target_compile_definitions(packetrf_fw
    PRIVATE
        NPR_RADIO_MODULATION_ID=${NPR_RADIO_MODULATION_ID}
        NPR_RADIO_NETWORK_ID=${NPR_RADIO_NETWORK_ID}
        NPR_RADIO_TX_POWER=${NPR_RADIO_TX_POWER}
        NPR_RADIO_RX_ONLY=${NPR_RADIO_RX_ONLY_VALUE}
        NPR_RADIO_FREQ_MHZ=${NPR_RADIO_FREQ_MHZ}
        NPR_RADIO_FREQ_SHIFT_MHZ=${NPR_RADIO_FREQ_SHIFT_MHZ}
        NPR_RADIO_CALLSIGN="${NPR_RADIO_CALLSIGN}"
        NPR_RADIO_REQUESTED_IP_SIZE=${NPR_RADIO_REQUESTED_IP_SIZE}
)

target_sources(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/config.cpp
        ${CMAKE_CURRENT_LIST_DIR}/callsign_codec.cpp
        ${CMAKE_CURRENT_LIST_DIR}/common/frame_codec.cpp
        ${CMAKE_CURRENT_LIST_DIR}/control/control_commands.cpp
        ${CMAKE_CURRENT_LIST_DIR}/control/interface_stats_provider.cpp
        ${CMAKE_CURRENT_LIST_DIR}/stats/npr_stats.cpp
        ${CMAKE_CURRENT_LIST_DIR}/frames/frame_decoder.cpp
        ${CMAKE_CURRENT_LIST_DIR}/frames/ipv4_frame.cpp
        ${CMAKE_CURRENT_LIST_DIR}/frames/null_frame.cpp
        ${CMAKE_CURRENT_LIST_DIR}/frames/signaling_frame.cpp
        ${CMAKE_CURRENT_LIST_DIR}/frames/tdma_allocation_frame.cpp
        ${CMAKE_CURRENT_LIST_DIR}/ipv4/ipv4_reassembly.cpp
        ${CMAKE_CURRENT_LIST_DIR}/ipv4/ipv4_segmenter.cpp
        ${CMAKE_CURRENT_LIST_DIR}/mac/mac_engine_factory.cpp
        ${CMAKE_CURRENT_LIST_DIR}/mac/master_mac_engine.cpp
        ${CMAKE_CURRENT_LIST_DIR}/mac/slave_connection_fsm.cpp
        ${CMAKE_CURRENT_LIST_DIR}/mac/slave_mac_engine.cpp
        ${CMAKE_CURRENT_LIST_DIR}/mac/tdma_sync_state.cpp
        ${CMAKE_CURRENT_LIST_DIR}/mac/uplink_frame_planner.cpp
        ${CMAKE_CURRENT_LIST_DIR}/network_config.cpp
        ${CMAKE_CURRENT_LIST_DIR}/phy/phy_tdm_executor.cpp
        ${CMAKE_CURRENT_LIST_DIR}/phy/radio_profile_registry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/phy/radio_rx_capture.cpp
        ${CMAKE_CURRENT_LIST_DIR}/phy/si4463_device.cpp
        ${CMAKE_CURRENT_LIST_DIR}/phy/tdm_slot_executor.cpp
        ${CMAKE_CURRENT_LIST_DIR}/phy/tdm_slot_timing_controller.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/pool_source_sync.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/runtime.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/radio_task_runner.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/network_bridge.cpp
        ${CMAKE_CURRENT_LIST_DIR}/stats/signaling_client_cache.cpp
        ${CMAKE_CURRENT_LIST_DIR}/uplink_buffer_state.cpp
)
