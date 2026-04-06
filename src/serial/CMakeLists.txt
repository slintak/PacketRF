target_sources(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/control_protocol.cpp
        ${CMAKE_CURRENT_LIST_DIR}/control_service.cpp
        ${CMAKE_CURRENT_LIST_DIR}/control_service_task_runner.cpp
)
