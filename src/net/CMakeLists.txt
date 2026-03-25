set(NET_ENABLE_LWIP ON CACHE BOOL "Enable lwIP runtime support")
set(NET_ENABLE_PPPOS OFF CACHE BOOL "Enable PPPoS over USB CDC")
set(NET_ENABLE_USB_NCM ON CACHE BOOL "Enable USB CDC-NCM netif component")
set(NET_ENABLE_W5500 OFF CACHE BOOL "Enable W5500 netif component")
set(NET_LWIP_ALLOW_TX_ON_RX_NETIF OFF CACHE BOOL "Allow lwIP forwarding to transmit on the same ingress netif")
if (NOT DEFINED NET_LWIP_ROUTING_LOGS)
    set(_NET_LWIP_ROUTING_LOGS_DEFAULT OFF)
    if (CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(_NET_LWIP_ROUTING_LOGS_DEFAULT ON)
    endif()
    set(
        NET_LWIP_ROUTING_LOGS
        ${_NET_LWIP_ROUTING_LOGS_DEFAULT}
        CACHE BOOL
        "Enable verbose lwIP route/forward trace UART logs"
    )
endif()
set(NET_UDP_ECHO_PORT 7007 CACHE STRING "UDP echo service port for PPPoS tests")
set(NET_COAP_PORT 5683 CACHE STRING "UDP port for firmware CoAP control interface")
set(NET_PPPOS_DUAL_CDC OFF CACHE BOOL "Expose two CDC interfaces (CDC0 logs + CDC1 PPPoS)")

if ((NET_ENABLE_LWIP OR NET_ENABLE_PPPOS OR NET_ENABLE_USB_NCM OR NET_ENABLE_W5500) AND NOT FW_ENABLE_FREERTOS)
    message(FATAL_ERROR "Networking components require FW_ENABLE_FREERTOS=ON")
endif()

if (NET_ENABLE_PPPOS AND NOT NET_ENABLE_LWIP)
    message(FATAL_ERROR "NET_ENABLE_PPPOS requires NET_ENABLE_LWIP=ON")
endif()

if (NET_ENABLE_W5500 AND NOT NET_ENABLE_LWIP)
    message(FATAL_ERROR "NET_ENABLE_W5500 requires NET_ENABLE_LWIP=ON")
endif()

if (NET_ENABLE_USB_NCM AND NOT NET_ENABLE_LWIP)
    message(FATAL_ERROR "NET_ENABLE_USB_NCM requires NET_ENABLE_LWIP=ON")
endif()

if (NOT NET_UDP_ECHO_PORT MATCHES "^[0-9]+$")
    message(FATAL_ERROR "NET_UDP_ECHO_PORT must be a number in range 1..65535")
endif()

if (NET_UDP_ECHO_PORT LESS 1 OR NET_UDP_ECHO_PORT GREATER 65535)
    message(FATAL_ERROR "NET_UDP_ECHO_PORT must be in range 1..65535")
endif()

if (NOT NET_COAP_PORT MATCHES "^[0-9]+$")
    message(FATAL_ERROR "NET_COAP_PORT must be a number in range 1..65535")
endif()

if (NET_COAP_PORT LESS 1 OR NET_COAP_PORT GREATER 65535)
    message(FATAL_ERROR "NET_COAP_PORT must be in range 1..65535")
endif()

if (NET_ENABLE_LWIP)
    set(NET_ENABLE_LWIP_VALUE 1)
else()
    set(NET_ENABLE_LWIP_VALUE 0)
endif()

if (NET_ENABLE_PPPOS)
    set(NET_ENABLE_PPPOS_VALUE 1)
else()
    set(NET_ENABLE_PPPOS_VALUE 0)
endif()

if (NET_ENABLE_W5500)
    set(NET_ENABLE_W5500_VALUE 1)
else()
    set(NET_ENABLE_W5500_VALUE 0)
endif()

if (NET_ENABLE_USB_NCM)
    set(NET_ENABLE_USB_NCM_VALUE 1)
else()
    set(NET_ENABLE_USB_NCM_VALUE 0)
endif()

if (NET_PPPOS_DUAL_CDC)
    set(NET_PPPOS_DUAL_CDC_VALUE 1)
else()
    set(NET_PPPOS_DUAL_CDC_VALUE 0)
endif()

if (NET_LWIP_ALLOW_TX_ON_RX_NETIF)
    set(NET_LWIP_ALLOW_TX_ON_RX_NETIF_VALUE 1)
else()
    set(NET_LWIP_ALLOW_TX_ON_RX_NETIF_VALUE 0)
endif()

if (NET_LWIP_ROUTING_LOGS)
    set(NET_LWIP_ROUTING_LOGS_VALUE 1)
else()
    set(NET_LWIP_ROUTING_LOGS_VALUE 0)
endif()

# Route-trace hook macro is consumed by lwipopts.h for both firmware sources
# and lwIP core sources compiled in this directory tree.
add_compile_definitions(NET_LWIP_ROUTING_LOGS=${NET_LWIP_ROUTING_LOGS_VALUE})

target_compile_definitions(packetrf_fw
    PRIVATE
        NET_ENABLE_LWIP=${NET_ENABLE_LWIP_VALUE}
        NET_ENABLE_PPPOS=${NET_ENABLE_PPPOS_VALUE}
        NET_ENABLE_USB_NCM=${NET_ENABLE_USB_NCM_VALUE}
        NET_ENABLE_W5500=${NET_ENABLE_W5500_VALUE}
        NET_PPPOS_DUAL_CDC=${NET_PPPOS_DUAL_CDC_VALUE}
        NET_LWIP_ALLOW_TX_ON_RX_NETIF=${NET_LWIP_ALLOW_TX_ON_RX_NETIF_VALUE}
        NET_UDP_ECHO_PORT=${NET_UDP_ECHO_PORT}
        NET_COAP_PORT=${NET_COAP_PORT}
)

target_include_directories(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
)

target_sources(packetrf_fw
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/eth/dhcp_binding_registry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/eth/interface_stats_provider.cpp
        ${CMAKE_CURRENT_LIST_DIR}/eth/arp_event.cpp
        ${CMAKE_CURRENT_LIST_DIR}/interface_config.cpp
        ${CMAKE_CURRENT_LIST_DIR}/network_config_provider.cpp
        ${CMAKE_CURRENT_LIST_DIR}/network_runtime_registry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/network_task_runner_logic.cpp
        ${CMAKE_CURRENT_LIST_DIR}/dhcps/control_commands.cpp
        ${CMAKE_CURRENT_LIST_DIR}/dhcps/dhcp_server.cpp
        ${CMAKE_CURRENT_LIST_DIR}/dhcps/dhcp_server_config.cpp
        ${CMAKE_CURRENT_LIST_DIR}/dhcps/dhcp_wire.cpp
        ${CMAKE_CURRENT_LIST_DIR}/pool/control_commands.cpp
        ${CMAKE_CURRENT_LIST_DIR}/pool/pool_config.cpp
        ${CMAKE_CURRENT_LIST_DIR}/pool/pool_types.cpp
        ${CMAKE_CURRENT_LIST_DIR}/pool/pool_manager.cpp
        ${CMAKE_CURRENT_LIST_DIR}/parp/config.cpp
        ${CMAKE_CURRENT_LIST_DIR}/parp/policy.cpp
        ${CMAKE_CURRENT_LIST_DIR}/parp/arp_reply.cpp
        ${CMAKE_CURRENT_LIST_DIR}/parp/ipv4_subnet.cpp
        ${CMAKE_CURRENT_LIST_DIR}/parp/runtime.cpp
        ${CMAKE_CURRENT_LIST_DIR}/parp/resolver.cpp
        ${CMAKE_CURRENT_LIST_DIR}/parp/route_policy_builder.cpp
        ${CMAKE_CURRENT_LIST_DIR}/routing_config.cpp
        ${CMAKE_CURRENT_LIST_DIR}/network_task_runner.cpp
)

if (NET_ENABLE_LWIP OR NET_ENABLE_PPPOS OR NET_ENABLE_W5500)
    target_link_libraries(packetrf_fw
        PRIVATE
            pico_async_context_freertos
            pico_lwip_freertos
    )
endif()

add_subdirectory(lwip)
add_subdirectory(services)
add_subdirectory(ppp)
add_subdirectory(usb)
add_subdirectory(eth)
