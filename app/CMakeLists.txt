set(APP_ENABLE_RADIO1 ON CACHE BOOL "Enable radio slot 1 task/runtime")
set(APP_ENABLE_RADIO2 OFF CACHE BOOL "Enable radio slot 2 task/runtime")

if (APP_ENABLE_RADIO1)
    set(APP_ENABLE_RADIO1_VALUE 1)
else()
    set(APP_ENABLE_RADIO1_VALUE 0)
endif()

if (APP_ENABLE_RADIO2)
    set(APP_ENABLE_RADIO2_VALUE 1)
else()
    set(APP_ENABLE_RADIO2_VALUE 0)
endif()

target_compile_definitions(packetrf_fw
    PRIVATE
        APP_ENABLE_RADIO1=${APP_ENABLE_RADIO1_VALUE}
        APP_ENABLE_RADIO2=${APP_ENABLE_RADIO2_VALUE}
)

target_sources(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/main.cpp
        ${CMAKE_CURRENT_LIST_DIR}/app_runtime.cpp
)
