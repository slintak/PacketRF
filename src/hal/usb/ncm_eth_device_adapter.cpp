#include "hal/usb/ncm_eth_device_adapter.hpp"

#include <cstring>

extern "C" {
#include "class/net/net_device.h"
}

namespace prf::hal::usb {

NcmEthDeviceAdapter::NcmEthDeviceAdapter(prf::usb::ncm::INcmDevice& device) : device_(device) {}

bool NcmEthDeviceAdapter::init() {
    if (initialized_) {
        return true;
    }
    if (!device_.init()) {
        return false;
    }
    update_lwip_mac();
    initialized_ = true;
    return true;
}

void NcmEthDeviceAdapter::service() {
    device_.service();
}

bool NcmEthDeviceAdapter::ready() const {
    return initialized_ && device_.ready();
}

bool NcmEthDeviceAdapter::link_up() const {
    return ready() && device_.link_up();
}

size_t NcmEthDeviceAdapter::mtu_bytes() const {
    static_assert(CFG_TUD_NET_MTU == prf::net::eth::kDefaultFrameBytesNoFcs, "TinyUSB NCM MTU must follow Ethernet frame contract");
    return prf::net::eth::kDefaultFrameBytesNoFcs;
}

const uint8_t* NcmEthDeviceAdapter::mac_address() const {
    return lwip_mac_.data();
}

void NcmEthDeviceAdapter::set_rx_wakeup_context(const TaskHandle_t task_handle) {
    (void)task_handle;
}

bool NcmEthDeviceAdapter::enqueue_tx_frame(const uint8_t* const frame, const size_t frame_size) {
    return ready() && device_.enqueue_tx_frame(frame, frame_size);
}

bool NcmEthDeviceAdapter::dequeue_rx_frame(uint8_t* const out, const size_t out_capacity, size_t* const out_size) {
    return ready() && device_.dequeue_rx_frame(out, out_capacity, out_size);
}

void NcmEthDeviceAdapter::update_lwip_mac() {
    const uint8_t* const host_mac = device_.mac_address();
    if (host_mac == nullptr) {
        lwip_mac_.fill(0u);
        return;
    }
    std::memcpy(lwip_mac_.data(), host_mac, lwip_mac_.size());
    // Keep local lwIP MAC distinct from the host-facing TinyUSB identity.
    lwip_mac_[5] ^= 0x01u;
}

}  // namespace prf::hal::usb
