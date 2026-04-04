#include "net/ppp/pppos.hpp"

#include <atomic>
#include <cstdio>
#include <cstdint>

#include "FreeRTOS.h"
#include "logger/logger.hpp"
#include "task.h"

extern "C" {
#include "lwip/ip4_addr.h"
#include "lwip/ip_addr.h"
#include "lwip/netif.h"
#include "lwip/tcpip.h"
#include "netif/ppp/ppp.h"
#include "netif/ppp/pppapi.h"
#include "netif/ppp/pppos.h"
}

namespace {

constexpr UBaseType_t kPppInputTaskPriority = tskIDLE_PRIORITY + 1;
constexpr configSTACK_DEPTH_TYPE kPppInputTaskStackWords = 1024;
constexpr TickType_t kPppRxIdleDelayTicks = pdMS_TO_TICKS(1);
constexpr uint32_t kPppRxChunkSize = 64;
constexpr uint32_t kPppTxRetryDelayUs = 100;
constexpr uint32_t kPppTxMaxRetries = 2000;
constexpr uint32_t kPppRxTraceEveryBytes = 64;
#if NET_PPPOS_DUAL_CDC
constexpr uint8_t kPppCdcInterface = 1;
#else
constexpr uint8_t kPppCdcInterface = 0;
#endif

struct PpposState {
    netif ppp_netif{};
    ppp_pcb* ppp = nullptr;
    std::atomic_bool link_up{false};
    std::atomic_bool relisten_pending{false};
    std::atomic_uint8_t phase{PPP_PHASE_DEAD};
    std::atomic_uint32_t tx_bytes{0};
    std::atomic_uint32_t rx_bytes{0};
    bool initialized = false;
};

PpposState g_state{};
prf::usb::cdc::ICdcIo* g_cdc_io = nullptr;
prf::net::IUdpEchoService* g_udp_echo = nullptr;

void ip4_from_u32_be(const uint32_t raw, ip4_addr_t* const out) {
    if (out == nullptr) {
        return;
    }
    IP4_ADDR(
        out,
        static_cast<uint8_t>((raw >> 24) & 0xFFu),
        static_cast<uint8_t>((raw >> 16) & 0xFFu),
        static_cast<uint8_t>((raw >> 8) & 0xFFu),
        static_cast<uint8_t>(raw & 0xFFu)
    );
}

const char* cdc_line_state_text(const uint8_t line_state) {
    if ((line_state & 0x03u) == 0x03u) {
        return "DTR|RTS";
    }
    if ((line_state & 0x01u) != 0u) {
        return "DTR";
    }
    if ((line_state & 0x02u) != 0u) {
        return "RTS";
    }
    return "none";
}

const char* ppp_error_name(const int err_code) {
    switch (err_code) {
        case PPPERR_NONE:
            return "NONE";
        case PPPERR_PARAM:
            return "PARAM";
        case PPPERR_OPEN:
            return "OPEN";
        case PPPERR_DEVICE:
            return "DEVICE";
        case PPPERR_ALLOC:
            return "ALLOC";
        case PPPERR_USER:
            return "USER";
        case PPPERR_CONNECT:
            return "CONNECT";
        case PPPERR_AUTHFAIL:
            return "AUTHFAIL";
        case PPPERR_PROTOCOL:
            return "PROTOCOL";
        case PPPERR_PEERDEAD:
            return "PEERDEAD";
        case PPPERR_IDLETIMEOUT:
            return "IDLETIMEOUT";
        case PPPERR_CONNECTTIME:
            return "CONNECTTIME";
        case PPPERR_LOOPBACK:
            return "LOOPBACK";
        default:
            return "UNKNOWN";
    }
}

const char* ppp_phase_name(const uint8_t phase) {
    switch (phase) {
        case PPP_PHASE_DEAD:
            return "DEAD";
        case PPP_PHASE_HOLDOFF:
            return "HOLDOFF";
        case PPP_PHASE_INITIALIZE:
            return "INITIALIZE";
        case PPP_PHASE_ESTABLISH:
            return "ESTABLISH";
        case PPP_PHASE_AUTHENTICATE:
            return "AUTH";
        case PPP_PHASE_NETWORK:
            return "NETWORK";
        case PPP_PHASE_RUNNING:
            return "RUNNING";
        case PPP_PHASE_TERMINATE:
            return "TERMINATE";
        case PPP_PHASE_DISCONNECT:
            return "DISCONNECT";
        default:
            return "OTHER";
    }
}

uint32_t ip4_to_u32_be(const ip4_addr_t* const ip) {
    if (ip == nullptr) {
        return 0u;
    }
    return (static_cast<uint32_t>(ip4_addr1(ip)) << 24u) | (static_cast<uint32_t>(ip4_addr2(ip)) << 16u) |
           (static_cast<uint32_t>(ip4_addr3(ip)) << 8u) | static_cast<uint32_t>(ip4_addr4(ip));
}

void log_link_addresses() {
    char local[IP4ADDR_STRLEN_MAX] = {0};
    char peer[IP4ADDR_STRLEN_MAX] = {0};
    (void)ip4addr_ntoa_r(netif_ip4_addr(&g_state.ppp_netif), local, sizeof(local));
    (void)ip4addr_ntoa_r(netif_ip4_gw(&g_state.ppp_netif), peer, sizeof(peer));
    PRF_LOG_INFO("pppos link up on cdc%u local=%s peer=%s", static_cast<unsigned>(kPppCdcInterface), local, peer);
}

u32_t ppp_output_cb(__unused ppp_pcb* pcb, const void* data, const u32_t len, __unused void* ctx) {
    if (g_cdc_io == nullptr || !g_cdc_io->init()) {
        return 0;
    }
    const uint32_t timeout_ms = (kPppTxRetryDelayUs * kPppTxMaxRetries) / 1000u;
    const u32_t sent = g_cdc_io->write(kPppCdcInterface, data, len, timeout_ms);
    g_state.tx_bytes.fetch_add(sent);

    if (sent == 0u) {
        const bool connected = g_cdc_io->connected(kPppCdcInterface);
        const uint8_t line_state = g_cdc_io->line_state(kPppCdcInterface);
        PRF_LOG_DEBUG(
            "pppos tx stalled cdc%u connected=%d line=%s",
            static_cast<unsigned>(kPppCdcInterface),
            connected ? 1 : 0,
            cdc_line_state_text(line_state)
        );
    }
    return sent;
}

void ppp_phase_notify_cb(__unused ppp_pcb* pcb, const uint8_t phase, __unused void* ctx) {
    g_state.phase.store(phase);
    PRF_LOG_DEBUG("pppos phase=%s(%u)", ppp_phase_name(phase), static_cast<unsigned>(phase));
}

void ppp_link_status_cb(__unused ppp_pcb* pcb, const int err_code, __unused void* ctx) {
    if (err_code == PPPERR_NONE) {
        g_state.link_up.store(true);
        log_link_addresses();
        if (g_udp_echo != nullptr) {
            (void)g_udp_echo->start(static_cast<uint16_t>(NET_UDP_ECHO_PORT));
        }
        return;
    }

    g_state.phase.store(PPP_PHASE_DEAD);
    g_state.link_up.store(false);
    g_state.relisten_pending.store(true);
    if (g_udp_echo != nullptr) {
        g_udp_echo->stop();
    }
    PRF_LOG_WARNING("pppos link down err=%s(%d)", ppp_error_name(err_code), err_code);
}

void ppp_input_task(__unused void* arg) {
    uint8_t rx_buffer[kPppRxChunkSize];
    bool last_connected = false;
    uint8_t last_line_state = 0xff;
    bool last_host_attached = false;

    for (;;) {
        if (g_cdc_io == nullptr || !g_cdc_io->init()) {
            vTaskDelay(kPppRxIdleDelayTicks);
            continue;
        }

        g_cdc_io->service();
        const bool connected = g_cdc_io->connected(kPppCdcInterface);
        const uint8_t line_state = g_cdc_io->line_state(kPppCdcInterface);
        if (connected != last_connected || line_state != last_line_state) {
            last_connected = connected;
            last_line_state = line_state;
            PRF_LOG_INFO(
                "pppos cdc%u state connected=%d line=%s",
                static_cast<unsigned>(kPppCdcInterface),
                connected ? 1 : 0,
                cdc_line_state_text(line_state)
            );
        }

        const bool host_attached = connected && ((line_state & 0x01u) != 0u);
        if (!host_attached && last_host_attached) {
            // Host dropped DTR: terminate current PPP session and re-arm listen mode.
            g_state.link_up.store(false);
            if (g_state.ppp != nullptr) {
                const err_t close_rc = pppapi_close(g_state.ppp, 0);
                if (close_rc != ERR_OK) {
                    PRF_LOG_DEBUG("pppos close on detach rc=%d", static_cast<int>(close_rc));
                }
            }
            g_state.relisten_pending.store(true);
        }
        last_host_attached = host_attached;

        if (g_state.relisten_pending.exchange(false) && g_state.ppp != nullptr) {
            const err_t listen_rc = pppapi_listen(g_state.ppp);
            if (listen_rc != ERR_OK) {
                PRF_LOG_WARNING("pppos relisten failed rc=%d", static_cast<int>(listen_rc));
            } else {
                PRF_LOG_INFO("pppos relisten armed on cdc%u", static_cast<unsigned>(kPppCdcInterface));
            }
        }

        if (!host_attached) {
            vTaskDelay(kPppRxIdleDelayTicks);
            continue;
        }

        const uint32_t available = g_cdc_io->available(kPppCdcInterface);
        if (available == 0u) {
            vTaskDelay(kPppRxIdleDelayTicks);
            continue;
        }

        const uint32_t to_read = (available > kPppRxChunkSize) ? kPppRxChunkSize : available;
        const uint32_t received = g_cdc_io->read(kPppCdcInterface, rx_buffer, to_read);
        if (received == 0u) {
            vTaskDelay(kPppRxIdleDelayTicks);
            continue;
        }

        if (g_state.ppp != nullptr) {
            const err_t rx_rc = pppos_input_tcpip(g_state.ppp, rx_buffer, static_cast<int>(received));
            if (rx_rc != ERR_OK) {
                PRF_LOG_WARNING("pppos input rejected rc=%d len=%lu", static_cast<int>(rx_rc), static_cast<unsigned long>(received));
            }
            const uint32_t total_rx = g_state.rx_bytes.fetch_add(received) + received;
            if ((total_rx % kPppRxTraceEveryBytes) < received) {
                PRF_LOG_DEBUG(
                    "pppos rx total=%lu last_chunk=%lu first_bytes=%02x %02x",
                    static_cast<unsigned long>(total_rx),
                    static_cast<unsigned long>(received),
                    static_cast<unsigned>(rx_buffer[0]),
                    static_cast<unsigned>(received > 1u ? rx_buffer[1] : 0u)
                );
            }
        }
    }
}

bool init_ppp(const prf::net::PppIpv4Config& cfg) {
    PRF_LOG_INFO("pppos init: create ppp pcb");
    g_state.ppp = pppapi_pppos_create(&g_state.ppp_netif, ppp_output_cb, ppp_link_status_cb, nullptr);
    if (g_state.ppp == nullptr) {
        return false;
    }

    ip4_addr_t local_ip{};
    ip4_addr_t peer_ip{};
    ip4_addr_t dns_ip{};
    ip4_from_u32_be(cfg.local_ip, &local_ip);
    ip4_from_u32_be(cfg.peer_ip, &peer_ip);
    ip4_from_u32_be(cfg.dns_server, &dns_ip);

    LOCK_TCPIP_CORE();
    NETIF_SET_CHECKSUM_CTRL(&g_state.ppp_netif, NETIF_CHECKSUM_ENABLE_ALL);
    ppp_set_auth(g_state.ppp, PPPAUTHTYPE_NONE, "", "");
    ppp_set_auth_required(g_state.ppp, 0);
    ppp_set_ipcp_ouraddr(g_state.ppp, &local_ip);
    ppp_set_ipcp_hisaddr(g_state.ppp, &peer_ip);
    if (cfg.dns_active) {
        ppp_set_ipcp_dnsaddr(g_state.ppp, 0, &dns_ip);
        ppp_set_ipcp_dnsaddr(g_state.ppp, 1, &dns_ip);
    }
#if PPP_NOTIFY_PHASE
    ppp_set_notify_phase_callback(g_state.ppp, ppp_phase_notify_cb);
#endif
    UNLOCK_TCPIP_CORE();

    if (pppapi_listen(g_state.ppp) != ERR_OK) {
        return false;
    }
    if (cfg.set_as_default_route && pppapi_set_default(g_state.ppp) != ERR_OK) {
        return false;
    }
    g_state.phase.store(PPP_PHASE_DEAD);
    g_state.relisten_pending.store(false);

    char local[IP4ADDR_STRLEN_MAX] = {0};
    char peer[IP4ADDR_STRLEN_MAX] = {0};
    (void)ip4addr_ntoa_r(&local_ip, local, sizeof(local));
    (void)ip4addr_ntoa_r(&peer_ip, peer, sizeof(peer));
    PRF_LOG_INFO(
        "pppos started on USB CDC%u (debug on CDC0) local=%s peer=%s",
        static_cast<unsigned>(kPppCdcInterface),
        local,
        peer
    );
    return true;
}

bool start_ppp_input_task() {
    PRF_LOG_INFO("pppos init: start input task");
    const BaseType_t created = xTaskCreate(
        ppp_input_task,
        "ppp-rx",
        kPppInputTaskStackWords,
        nullptr,
        kPppInputTaskPriority,
        nullptr
    );
    return created == pdPASS;
}

}  // namespace

namespace prf::net {

PpposService::PpposService(usb::cdc::ICdcIo& cdc, IUdpEchoService& udp_echo)
    : cdc_(cdc), udp_echo_(udp_echo) {}

PpposService& PpposService::instance() {
    static PpposService service(usb::cdc::default_io(), default_udp_echo_service());
    return service;
}

bool PpposService::init() {
    PppIpv4Config cfg{};
    cfg.local_ip = 0x0A460001u;  // 10.70.0.1
    cfg.peer_ip = 0x0A460002u;   // 10.70.0.2
    cfg.dns_active = false;
    cfg.dns_server = 0u;
    return init(cfg);
}

bool PpposService::init(const PppIpv4Config& cfg) {
    if (g_state.initialized) {
        return true;
    }

    g_cdc_io = &cdc_;
    g_udp_echo = &udp_echo_;

    PRF_LOG_INFO("pppos init begin");
    if (!g_cdc_io->init()) {
        PRF_LOG_ERROR("pppos init failed: cdc io init");
        return false;
    }

    if (!init_ppp(cfg)) {
        PRF_LOG_ERROR("pppos init failed: ppp create/listen");
        return false;
    }

    if (!start_ppp_input_task()) {
        PRF_LOG_ERROR("pppos init failed: ppp input task");
        return false;
    }

    g_state.initialized = true;
    PRF_LOG_INFO("pppos init done");
    return true;
}

bool PpposService::link_up() const {
    return g_state.link_up.load();
}

bool PpposService::status_snapshot(PpposStatusSnapshot* const out) const {
    if (out == nullptr) {
        return false;
    }

    *out = PpposStatusSnapshot{};
    out->initialized = g_state.initialized;
    out->link_up = g_state.link_up.load();
    out->relisten_pending = g_state.relisten_pending.load();
    out->phase = g_state.phase.load();
    out->tx_bytes = g_state.tx_bytes.load();
    out->rx_bytes = g_state.rx_bytes.load();
    out->cdc_interface = kPppCdcInterface;

    if (g_cdc_io != nullptr) {
        out->cdc_backend_ready = g_cdc_io->init();
        if (out->cdc_backend_ready) {
            out->cdc_connected = g_cdc_io->connected(kPppCdcInterface);
            out->cdc_line_state = g_cdc_io->line_state(kPppCdcInterface);
            out->cdc_available_bytes = g_cdc_io->available(kPppCdcInterface);
        }
    }

    if (g_state.ppp != nullptr || g_state.initialized) {
        LOCK_TCPIP_CORE();
        out->netif_available = true;
        std::snprintf(
            out->netif_name,
            sizeof(out->netif_name),
            "%c%c%u",
            g_state.ppp_netif.name[0],
            g_state.ppp_netif.name[1],
            g_state.ppp_netif.num
        );
        out->netif_up = netif_is_up(&g_state.ppp_netif) != 0u;
        out->netif_link_up = netif_is_link_up(&g_state.ppp_netif) != 0u;
        out->local_ip = ip4_to_u32_be(netif_ip4_addr(&g_state.ppp_netif));
        out->peer_ip = ip4_to_u32_be(netif_ip4_gw(&g_state.ppp_netif));
        UNLOCK_TCPIP_CORE();
    }

    return true;
}

void PpposService::log_status() const {
    if (g_cdc_io == nullptr) {
        PRF_LOG_INFO("pppos status: cdc backend unavailable");
        return;
    }
    const int connected = g_cdc_io->connected(kPppCdcInterface) ? 1 : 0;
    const char* line_state = cdc_line_state_text(g_cdc_io->line_state(kPppCdcInterface));
    const uint32_t avail = g_cdc_io->available(kPppCdcInterface);
    const uint8_t phase = g_state.phase.load();
    const int relisten_pending = g_state.relisten_pending.load() ? 1 : 0;

    PRF_LOG_INFO(
        "pppos status: link=%s phase=%s cdc%u connected=%d line=%s avail=%lu rx=%lu tx=%lu relisten=%d",
        link_up() ? "up" : "down",
        ppp_phase_name(phase),
        static_cast<unsigned>(kPppCdcInterface),
        connected,
        line_state,
        static_cast<unsigned long>(avail),
        static_cast<unsigned long>(g_state.rx_bytes.load()),
        static_cast<unsigned long>(g_state.tx_bytes.load()),
        relisten_pending
    );
}

}  // namespace prf::net
