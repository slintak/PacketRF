#ifndef LWIPOPTS_H
#define LWIPOPTS_H

// FreeRTOS mode (NO_SYS=0) with raw lwIP APIs.
#define NO_SYS                                  0
#define SYS_LIGHTWEIGHT_PROT                    1

// Keep IPv4-only in current profile. Ethernet/ARP stay enabled to be W5500-ready.
#define LWIP_IPV4                               1
#define LWIP_IPV6                               0
#define LWIP_ARP                                1
#define LWIP_ETHERNET                           1
#define LWIP_ICMP                               1
#define IP_FORWARD                              1
#define LWIP_RAW                                1
#define LWIP_UDP                                1
#define LWIP_TCP                                1
#define IP_REASSEMBLY                           1
#define IP_FRAG                                 1
#define LWIP_DHCP                               0
#define LWIP_AUTOIP                             0
#define LWIP_DNS                                1
#define LWIP_IP_ACCEPT_UDP_PORT(dst_port)       ((dst_port) == PP_NTOHS(67))
#define LWIP_HOOK_FILENAME                      "parp_route_hook.h"
#define LWIP_HOOK_IP4_ROUTE_SRC(src, dest)      parp_route_hook((src), (dest))
#define LWIP_HOOK_IP4_FORWARD_OUT(src, dest, inp, selected) \
    parp_forward_out_hook((src), (dest), (inp), (selected))
#ifndef NET_LWIP_ROUTING_LOGS
#define NET_LWIP_ROUTING_LOGS                   0
#endif
#if NET_LWIP_ROUTING_LOGS
#define LWIP_HOOK_IP4_ROUTE_RESULT(src, dest, selected, via_policy_hook) \
    parp_route_result_hook((src), (dest), (selected), (via_policy_hook))
#define LWIP_HOOK_IP4_FORWARD_DROP(src, dest, inp, out, reason) \
    parp_forward_drop_hook((src), (dest), (inp), (out), (reason))
#endif
#define LWIP_NETIF_STATUS_CALLBACK              1
#define LWIP_NETIF_LINK_CALLBACK                1
#define LWIP_STATS                              1
#define LWIP_STATS_DISPLAY                      0
#define MIB2_STATS                              1
#define LINK_STATS                              1
#define IP_STATS                                1
#define UDP_STATS                               1
#define TCP_STATS                               1
#define MEM_STATS                               1

// Use raw callback APIs in current profile.
#define LWIP_SOCKET                             0
#define LWIP_NETCONN                            0
#define LWIP_NETIF_API                          0

// Memory profile sized for RP2350 while leaving room for app tasks.
#define MEM_ALIGNMENT                           4
#define MEM_SIZE                                (24 * 1024)
#define MEMP_NUM_PBUF                           32
#define MEMP_NUM_RAW_PCB                        8
#define MEMP_NUM_UDP_PCB                        8
#define MEMP_NUM_TCP_PCB                        8
#define MEMP_NUM_TCP_PCB_LISTEN                 4
#define MEMP_NUM_TCP_SEG                        32
#define MEMP_NUM_SYS_TIMEOUT                    16
#define PBUF_POOL_SIZE                          32
#define PBUF_POOL_BUFSIZE                       512

// Required by the lwIP FreeRTOS sys_arch port: defaults are 0 and assert.
#define TCPIP_THREAD_STACKSIZE                  2048
#define TCPIP_THREAD_PRIO                       3
#define TCPIP_MBOX_SIZE                         16
#define DEFAULT_THREAD_STACKSIZE                1024
#define DEFAULT_THREAD_PRIO                     2
#define DEFAULT_RAW_RECVMBOX_SIZE               8

#define LWIP_TCPIP_CORE_LOCKING                 1
#define LWIP_TCPIP_CORE_LOCKING_INPUT           1
#define PICO_LWIP_CUSTOM_LOCK_TCPIP_CORE        1

// Software checksum generation/verification is required for virtual netifs and
// routed traffic between lwIP interfaces (e.g. npX <-> PPPoS).
#define LWIP_CHECKSUM_CTRL_PER_NETIF           1
#define CHECKSUM_GEN_IP                         1
#define CHECKSUM_GEN_UDP                        1
#define CHECKSUM_GEN_TCP                        1
#define CHECKSUM_GEN_ICMP                       1
#define CHECKSUM_CHECK_IP                       1
#define CHECKSUM_CHECK_UDP                      1
#define CHECKSUM_CHECK_TCP                      1
#define CHECKSUM_CHECK_ICMP                     1

/// When enabled, lwIP forwarding can transmit packet on the same netif where
/// it was received. Keep disabled by default until explicit route policy for
/// same-interface forwarding is implemented.
#ifndef NET_LWIP_ALLOW_TX_ON_RX_NETIF
#define NET_LWIP_ALLOW_TX_ON_RX_NETIF           0
#endif
#define IP_FORWARD_ALLOW_TX_ON_RX_NETIF         NET_LWIP_ALLOW_TX_ON_RX_NETIF

#ifndef NET_ENABLE_PPPOS
#define NET_ENABLE_PPPOS                    0
#endif

#if NET_ENABLE_PPPOS
#define PPP_SUPPORT                             1
#define PPPOS_SUPPORT                           1
#define LWIP_PPP_API                            1
#define PPP_SERVER                              1
#define PPP_NOTIFY_PHASE                        1
#define PPP_AUTH_SUPPORT                        1
#define PAP_SUPPORT                             1
#define CHAP_SUPPORT                            0
#define MSCHAP_SUPPORT                          0
#define EAP_SUPPORT                             0
#define CCP_SUPPORT                             0
#define MPPE_SUPPORT                            0
#define PPP_INPROC_IRQ_SAFE                     0

#define PPP_IPV4_SUPPORT                        1
#define PPP_IPV6_SUPPORT                        0

#define MEMP_NUM_PPP_PCB                        1
#define MEMP_NUM_PPPOS_PCB                      1
#define MEMP_NUM_PPP_API_MSG                    8
#else
#define PPP_SUPPORT                             0
#define PPPOS_SUPPORT                           0
#define LWIP_PPP_API                            0
#define PPP_SERVER                              0
#define PPP_NOTIFY_PHASE                        0
#endif

#define LWIP_TIMEVAL_PRIVATE                    0
#define LWIP_PROVIDE_ERRNO                      1

#endif /* LWIPOPTS_H */
