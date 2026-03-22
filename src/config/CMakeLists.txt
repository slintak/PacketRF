target_sources(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/config_store.cpp
        ${CMAKE_CURRENT_LIST_DIR}/littlefs_recovery_policy.cpp
        ${CMAKE_CURRENT_LIST_DIR}/pico_littlefs_backend.cpp
        ${CMAKE_SOURCE_DIR}/third_party/littlefs/lfs.c
        ${CMAKE_SOURCE_DIR}/third_party/littlefs/lfs_util.c
)

# LittleFS partition size is owned by config module.
if (NOT DEFINED CONFIG_LFS_PARTITION_SIZE_BYTES)
    set(CONFIG_LFS_PARTITION_SIZE_BYTES 131072 CACHE STRING "LittleFS partition size in bytes (must be multiple of 4096)")
    message(WARNING "CONFIG_LFS_PARTITION_SIZE_BYTES not set; defaulting to 131072 bytes")
endif()
if (NOT CONFIG_LFS_PARTITION_SIZE_BYTES MATCHES "^[0-9]+$")
    message(FATAL_ERROR "CONFIG_LFS_PARTITION_SIZE_BYTES must be a positive integer, got '${CONFIG_LFS_PARTITION_SIZE_BYTES}'")
endif()
if (CONFIG_LFS_PARTITION_SIZE_BYTES LESS 4096)
    message(FATAL_ERROR "CONFIG_LFS_PARTITION_SIZE_BYTES must be >= 4096")
endif()
math(EXPR CONFIG_LFS_PARTITION_SIZE_BYTES_MOD "${CONFIG_LFS_PARTITION_SIZE_BYTES} % 4096")
if (NOT CONFIG_LFS_PARTITION_SIZE_BYTES_MOD EQUAL 0)
    message(FATAL_ERROR "CONFIG_LFS_PARTITION_SIZE_BYTES must be a multiple of 4096")
endif()

target_compile_definitions(packetrf_fw
    PRIVATE
        CONFIG_LFS_PARTITION_SIZE_BYTES=${CONFIG_LFS_PARTITION_SIZE_BYTES}
)

# Host-only file backend is intentionally excluded from firmware target.

target_include_directories(packetrf_fw
    PRIVATE
        ${CMAKE_SOURCE_DIR}/third_party/littlefs
)

target_link_libraries(packetrf_fw
    PRIVATE
        hardware_flash
        pico_flash
)
