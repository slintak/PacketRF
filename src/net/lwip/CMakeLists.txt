target_include_directories(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
)

if (NET_ENABLE_LWIP)
    target_sources(packetrf_fw
        PRIVATE
            ${CMAKE_CURRENT_LIST_DIR}/parp_route_hook.cpp
            ${CMAKE_CURRENT_LIST_DIR}/runtime.cpp
    )
endif()
