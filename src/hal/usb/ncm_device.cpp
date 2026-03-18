#include "hal/usb/ncm_device.hpp"

#ifdef FW_HOST_TESTS_ONLY

#include <array>

namespace prf::usb::ncm {
namespace {

std::array<uint8_t, 6> g_mac{0x02u, 0x50u, 0x52u, 0x46u, 0x23u, 0x50u};
constexpr char kMacString[] = "025052462350";

}  // namespace

bool init() { return true; }
void service() {}
bool ready() { return true; }
bool link_up() { return true; }
bool dequeue_rx_frame(uint8_t*, size_t, size_t*) { return false; }
bool enqueue_tx_frame(const uint8_t*, size_t) { return true; }
const uint8_t* mac_address() { return g_mac.data(); }

}  // namespace prf::usb::ncm

extern "C" const char* packetrf_usb_ncm_mac_string(void) {
    return kMacString;
}

#else

#include <array>
#include <atomic>
#include <cstring>

#include "pico/critical_section.h"
#include "pico/unique_id.h"

extern "C" {
#include "device/usbd.h"
#include "class/net/net_device.h"
}

extern "C" uint8_t tud_network_mac_address[6];

namespace prf::usb::ncm {

struct QueuedFrame {
    std::array<uint8_t, CFG_TUD_NET_MTU> bytes{};
    uint16_t size = 0u;
    bool occupied = false;
};

constexpr size_t kMaxFrameBytes = CFG_TUD_NET_MTU;

struct QueueState {
    QueuedFrame rx{};
    QueuedFrame tx{};
    critical_section_t guard{};
    bool guard_initialized = false;
};

QueueState g_queue{};
std::atomic_bool g_initialized{false};
std::atomic_bool g_link_up{false};
std::atomic_bool g_tx_in_flight{false};
std::array<char, 13> g_mac_string{};

void complete_tx_frame();

bool push_rx_frame(const uint8_t* const src, const uint16_t size) {
    if (src == nullptr || size == 0u || size > kMaxFrameBytes) {
        return false;
    }

    critical_section_enter_blocking(&g_queue.guard);
    if (g_queue.rx.occupied) {
        critical_section_exit(&g_queue.guard);
        return false;
    }

    auto& frame = g_queue.rx;
    std::memcpy(frame.bytes.data(), src, size);
    frame.size = size;
    frame.occupied = true;
    critical_section_exit(&g_queue.guard);
    return true;
}

bool pop_rx_frame(uint8_t* const out, const size_t out_capacity, size_t* const out_size) {
    if (out == nullptr || out_size == nullptr) {
        return false;
    }

    critical_section_enter_blocking(&g_queue.guard);
    if (!g_queue.rx.occupied) {
        critical_section_exit(&g_queue.guard);
        return false;
    }

    auto& frame = g_queue.rx;
    if (!frame.occupied || frame.size > out_capacity) {
        critical_section_exit(&g_queue.guard);
        return false;
    }

    std::memcpy(out, frame.bytes.data(), frame.size);
    *out_size = frame.size;
    frame.size = 0u;
    frame.occupied = false;
    critical_section_exit(&g_queue.guard);
    return true;
}

bool push_tx_frame(const uint8_t* const src, const size_t size) {
    if (src == nullptr || size == 0u || size > kMaxFrameBytes) {
        return false;
    }

    critical_section_enter_blocking(&g_queue.guard);
    if (g_queue.tx.occupied) {
        critical_section_exit(&g_queue.guard);
        return false;
    }

    auto& frame = g_queue.tx;
    std::memcpy(frame.bytes.data(), src, size);
    frame.size = static_cast<uint16_t>(size);
    frame.occupied = true;
    critical_section_exit(&g_queue.guard);
    return true;
}

QueuedFrame* begin_tx_frame() {
    if (!g_initialized.load(std::memory_order_acquire) || !tud_ready()) {
        g_link_up.store(false, std::memory_order_release);
        return nullptr;
    }
    g_link_up.store(true, std::memory_order_release);

    if (g_tx_in_flight.load(std::memory_order_acquire)) {
        return nullptr;
    }

    QueuedFrame* frame = nullptr;
    critical_section_enter_blocking(&g_queue.guard);
    if (!g_queue.tx.occupied) {
        critical_section_exit(&g_queue.guard);
        return nullptr;
    }
    frame = &g_queue.tx;
    if (frame == nullptr || !frame->occupied || frame->size == 0u || !tud_network_can_xmit(frame->size)) {
        critical_section_exit(&g_queue.guard);
        return nullptr;
    }
    g_tx_in_flight.store(true, std::memory_order_release);
    critical_section_exit(&g_queue.guard);
    return frame;
}

bool maybe_start_tx() {
    QueuedFrame* const frame = begin_tx_frame();
    if (frame == nullptr) {
        return false;
    }
    tud_network_xmit(frame, 0u);
    complete_tx_frame();
    return true;
}

void complete_tx_frame() {
    critical_section_enter_blocking(&g_queue.guard);
    if (g_queue.tx.occupied) {
        auto& frame = g_queue.tx;
        frame.size = 0u;
        frame.occupied = false;
    }
    g_tx_in_flight.store(false, std::memory_order_release);
    critical_section_exit(&g_queue.guard);
}

void init_mac_identity() {
    pico_unique_board_id_t board_id{};
    pico_get_unique_board_id(&board_id);
    tud_network_mac_address[3] = board_id.id[0];
    tud_network_mac_address[4] = board_id.id[1];
    tud_network_mac_address[5] = board_id.id[2];

    static constexpr char kHex[] = "0123456789ABCDEF";
    for (size_t i = 0u; i < 6u; ++i) {
        g_mac_string[i * 2u] = kHex[(tud_network_mac_address[i] >> 4u) & 0x0Fu];
        g_mac_string[i * 2u + 1u] = kHex[tud_network_mac_address[i] & 0x0Fu];
    }
    g_mac_string[12] = '\0';
}

bool init() {
    if (g_initialized.load(std::memory_order_acquire)) {
        return true;
    }
    if (!g_queue.guard_initialized) {
        critical_section_init(&g_queue.guard);
        g_queue.guard_initialized = true;
    }
    init_mac_identity();
    g_initialized.store(true, std::memory_order_release);
    return true;
}

void service() {
    if (!g_initialized.load(std::memory_order_acquire)) {
        return;
    }
    tud_task();
    (void)maybe_start_tx();
}

bool ready() {
    return g_initialized.load(std::memory_order_acquire) && tud_ready();
}

bool link_up() {
    return g_link_up.load(std::memory_order_acquire);
}

bool dequeue_rx_frame(uint8_t* const out, const size_t out_capacity, size_t* const out_size) {
    if (!pop_rx_frame(out, out_capacity, out_size)) {
        return false;
    }
    tud_network_recv_renew();
    return true;
}

bool enqueue_tx_frame(const uint8_t* const frame, const size_t frame_size) {
    if (!push_tx_frame(frame, frame_size)) {
        return false;
    }
    (void)maybe_start_tx();
    return true;
}

const uint8_t* mac_address() {
    return tud_network_mac_address;
}

}  // namespace prf::usb::ncm

extern "C" const char* packetrf_usb_ncm_mac_string(void) {
    (void)prf::usb::ncm::init();
    return prf::usb::ncm::g_mac_string.data();
}

extern "C" {

uint8_t tud_network_mac_address[6] = {0x02u, 0x50u, 0x52u, 0x46u, 0x23u, 0x50u};

bool tud_network_recv_cb(const uint8_t* const src, const uint16_t size) {
    return prf::usb::ncm::init() && prf::usb::ncm::push_rx_frame(src, size);
}

uint16_t tud_network_xmit_cb(uint8_t* const dst, void* const ref, const uint16_t arg) {
    (void)arg;
    if (dst == nullptr || ref == nullptr) {
        return 0u;
    }
    const auto* frame = static_cast<const prf::usb::ncm::QueuedFrame*>(ref);
    if (!frame->occupied || frame->size == 0u) {
        return 0u;
    }
    std::memcpy(dst, frame->bytes.data(), frame->size);
    return frame->size;
}

void tud_network_init_cb(void) {
    (void)prf::usb::ncm::init();
    tud_network_recv_renew();
}

}

#endif
