target_sources(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/control_commands.cpp
        ${CMAKE_CURRENT_LIST_DIR}/ed25519.cpp
        ${CMAKE_CURRENT_LIST_DIR}/device_random_source.cpp
        ${CMAKE_CURRENT_LIST_DIR}/device_key_store.cpp
        ${CMAKE_CURRENT_LIST_DIR}/keyring_store.cpp
        ${CMAKE_CURRENT_LIST_DIR}/key_service.cpp
        ${CMAKE_SOURCE_DIR}/third_party/monocypher/src/monocypher.c
        ${CMAKE_SOURCE_DIR}/third_party/monocypher/src/optional/monocypher-ed25519.c
)

target_include_directories(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_SOURCE_DIR}/third_party/monocypher/src
        ${CMAKE_SOURCE_DIR}/third_party/monocypher/src/optional
)

target_link_libraries(packetrf_fw
    PRIVATE
        pico_rand
)
