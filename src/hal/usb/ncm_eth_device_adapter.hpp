#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "hal/usb/ncm_device.hpp"
#include "net/eth/netif.hpp"

namespace prf::hal::usb {

/**
 * \brief Ethernet-device adapter over TinyUSB NCM backend.
 *
 * The adapter exposes USB NCM as a generic Ethernet-like L2 device for
 * `net::eth::EthNetifRuntime`.
 */
class NcmEthDeviceAdapter final : public net::eth::IEthernetDevice {
public:
    /// Wraps one TinyUSB NCM device instance as generic Ethernet backend.
    explicit NcmEthDeviceAdapter(prf::usb::ncm::INcmDevice& device);

    /// Initializes TinyUSB NCM backend and snapshots local lwIP MAC identity.
    bool init() override;
    /// Services USB stack and RX/TX queues.
    void service() override;
    /// Returns true when TinyUSB network function is fully operational.
    bool ready() const override;
    /// Returns host-link state as reported by TinyUSB NCM backend.
    bool link_up() const override;
    /// Returns maximum Ethernet frame bytes without FCS (contract value 1514).
    size_t mtu_bytes() const override;
    /// Returns local lwIP MAC address used on PacketRF side.
    const uint8_t* mac_address() const override;
    /// USB backend does not use task wake notifications.
    void set_rx_wakeup_context(TaskHandle_t task_handle) override;
    /// Enqueues one Ethernet frame for USB NCM transmission.
    bool enqueue_tx_frame(const uint8_t* frame, size_t frame_size) override;
    /// Dequeues one Ethernet frame received from USB host.
    bool dequeue_rx_frame(uint8_t* out, size_t out_capacity, size_t* out_size) override;

private:
    void update_lwip_mac();

    prf::usb::ncm::INcmDevice& device_;
    std::array<uint8_t, 6> lwip_mac_{};
    bool initialized_ = false;
};

}  // namespace prf::hal::usb
