if (NET_ENABLE_PPPOS)
    target_sources(packetrf_fw
        PRIVATE
            ${CMAKE_CURRENT_LIST_DIR}/pppos.cpp
            ${CMAKE_CURRENT_LIST_DIR}/pppos_service_task_runner.cpp
            ${CMAKE_CURRENT_LIST_DIR}/pppos_interface_stats_provider.cpp
    )
endif()
