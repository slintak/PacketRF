#pragma once

#include <cstddef>
#include <cstdint>

namespace prf::usb::ncm {

class INcmDevice {
public:
    virtual ~INcmDevice() = default;

    virtual bool init() = 0;
    virtual void service() = 0;
    virtual bool ready() const = 0;
    virtual bool link_up() const = 0;
    virtual bool dequeue_rx_frame(uint8_t* out, size_t out_capacity, size_t* out_size) = 0;
    virtual bool enqueue_tx_frame(const uint8_t* frame, size_t frame_size) = 0;
    virtual const uint8_t* mac_address() const = 0;
};

bool init();
void service();
bool ready();
bool link_up();
bool dequeue_rx_frame(uint8_t* out, size_t out_capacity, size_t* out_size);
bool enqueue_tx_frame(const uint8_t* frame, size_t frame_size);
const uint8_t* mac_address();

extern "C" const char* packetrf_usb_ncm_mac_string(void);

class TinyUsbNcmDevice final : public INcmDevice {
public:
    bool init() override { return ncm::init(); }
    void service() override { ncm::service(); }
    bool ready() const override { return ncm::ready(); }
    bool link_up() const override { return ncm::link_up(); }
    bool dequeue_rx_frame(uint8_t* out, size_t out_capacity, size_t* out_size) override {
        return ncm::dequeue_rx_frame(out, out_capacity, out_size);
    }
    bool enqueue_tx_frame(const uint8_t* frame, size_t frame_size) override {
        return ncm::enqueue_tx_frame(frame, frame_size);
    }
    const uint8_t* mac_address() const override { return ncm::mac_address(); }
};

inline INcmDevice& default_device() {
    static TinyUsbNcmDevice device;
    return device;
}

}  // namespace prf::usb::ncm
