target_include_directories(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
)

target_sources(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/afsk/bit_buffer.cpp
        ${CMAKE_CURRENT_LIST_DIR}/afsk/decoder.cpp
        ${CMAKE_CURRENT_LIST_DIR}/ax25/fcs.cpp
        ${CMAKE_CURRENT_LIST_DIR}/ax25/frame_decoder.cpp
        ${CMAKE_CURRENT_LIST_DIR}/ax25/parser.cpp
        ${CMAKE_CURRENT_LIST_DIR}/hdlc/decoder.cpp
        ${CMAKE_CURRENT_LIST_DIR}/rx_pipeline.cpp
)
