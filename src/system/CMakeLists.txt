target_sources(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/task_health.cpp
        ${CMAKE_CURRENT_LIST_DIR}/memory_telemetry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/system_task_runner.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime_system_service.cpp
)
