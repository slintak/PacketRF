if (NET_ENABLE_LWIP)
    target_sources(packetrf_fw
        PRIVATE
            ${CMAKE_CURRENT_LIST_DIR}/coap_service.cpp
            ${CMAKE_CURRENT_LIST_DIR}/coap_service_task_runner.cpp
    )
endif()

if (NET_ENABLE_PPPOS)
    target_sources(packetrf_fw
        PRIVATE
            ${CMAKE_CURRENT_LIST_DIR}/udp_echo.cpp
    )
endif()
