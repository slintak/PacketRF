if (NET_ENABLE_W5500)
    target_sources(packetrf_fw
        PRIVATE
            ${CMAKE_CURRENT_LIST_DIR}/netif.cpp
    )
endif()
