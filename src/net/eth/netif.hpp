#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <span>

#if __has_include("FreeRTOS.h")
#include "FreeRTOS.h"
#include "task.h"
#else
using TaskHandle_t = void*;
#endif

#if __has_include("lwip/err.h")
#ifdef __cplusplus
extern "C" {
#endif
#include "lwip/err.h"
#ifdef __cplusplus
struct netif;
struct pbuf;
}
#endif
#else
using err_t = signed char;
struct netif;
struct pbuf;
#endif

#include "net/lwip/runtime.hpp"
#include "net/eth/arp_event.hpp"
#include "net/eth/device_contract.hpp"
#include "net/interface_config.hpp"
#include "net/parp/status.hpp"
#include "net/pool/pool_manager.hpp"

namespace prf::net::parp {
class InterfaceParpRuntime;
}

namespace prf::net::eth {

/**
 * \brief Abstraction of Ethernet-capable L2 device used by lwIP netif runtime.
 *
 * The implementation is expected to come from HAL (for example W5500 MACRAW
 * backend) and be injected into this runtime by upper composition layers.
 */
class IEthernetDevice {
public:
    virtual ~IEthernetDevice() = default;

    /// Initializes backend transport and device state.
    virtual bool init() = 0;
    /// Runs backend periodic servicing (polling, deferred completion, etc.).
    virtual void service() = 0;
    /// Returns true when backend can exchange Ethernet frames.
    virtual bool ready() const = 0;
    /// Returns current physical link state.
    virtual bool link_up() const = 0;
    /**
     * \brief Returns maximum Ethernet frame size without FCS.
     *
     * Contract: value is full Ethernet frame length (L2 header + payload),
     * excluding the 4-byte FCS trailer. Typical Ethernet value is 1514 bytes.
     */
    virtual size_t mtu_bytes() const = 0;
    /// Returns 6-byte source MAC identity used by lwIP for this interface.
    virtual const uint8_t* mac_address() const = 0;
    /// Attaches network-task wake handle used by IRQ-capable backends.
    virtual void set_rx_wakeup_context(TaskHandle_t task_handle) = 0;
    /// Queues one complete Ethernet frame for transmission.
    virtual bool enqueue_tx_frame(const uint8_t* frame, size_t frame_size) = 0;
    /// Dequeues one received Ethernet frame.
    virtual bool dequeue_rx_frame(uint8_t* out, size_t out_capacity, size_t* out_size) = 0;
};

/// Outcome of ingress ARP handler decision.
enum class ArpIngressHandlerResult : uint8_t {
    PassToLwip = 0u,
    Consumed,
};

/// Rich ARP ingress context provided to policy handlers.
struct ArpIngressContext final {
    std::string_view iface_name{};
    const uint8_t* ingress_mac = nullptr;
    const uint8_t* frame = nullptr;
    size_t frame_size = 0u;
    ArpFrameEvent event{};
    bool (*emit_tx_frame)(void* user_ctx, const uint8_t* frame, size_t frame_size) = nullptr;
    void* emit_tx_frame_user_ctx = nullptr;
};

/**
 * \brief Ingress ARP hook used for proxy/policy decisions.
 *
 * The hook is called for parsed ingress ARP requests before they are converted
 * to pbuf and passed to lwIP.
 */
class IArpIngressHandler {
public:
    virtual ~IArpIngressHandler() = default;
    virtual ArpIngressHandlerResult on_arp_request(const ArpIngressContext& context) = 0;
};

/**
 * \brief Runtime status snapshot for diagnostics/control surfaces.
 */
struct EthNetifStatusSnapshot final {
    bool initialized = false;
    bool ready = false;
    bool link_up = false;
    bool netif_up = false;
    bool netif_link_up = false;
    uint32_t ip = 0u;
    uint32_t subnet_mask = 0u;
    uint32_t gateway = 0u;
    bool dns_active = false;
    uint32_t dns_server = 0u;
    uint64_t rx_frames = 0u;
    uint64_t tx_frames = 0u;
    uint64_t rx_bytes = 0u;
    uint64_t tx_bytes = 0u;
};

/**
 * \brief Current lwIP netif binding snapshot.
 */
struct EthNetifBindingSnapshot final {
    bool valid = false;
    struct netif* lwip_netif = nullptr;
    uint32_t ip = 0u;
    uint32_t subnet_mask = 0u;
    bool link_up = false;
    uint32_t revision = 0u;
};

err_t eth_linkoutput(struct netif* iface, struct pbuf* p);
err_t eth_netif_init_fn(struct netif* iface);

/**
 * \brief Generic Ethernet lwIP netif runtime over injected L2 device.
 *
 * This runtime owns lwIP netif registration and frame flow adaptation, while
 * physical transport remains in injected HAL device implementation.
 */
class EthNetifRuntime final {
public:
    explicit EthNetifRuntime(const char* iface_name = "et1");
    ~EthNetifRuntime();

    /// Binds backend device before first init.
    /// Returns false when trying to switch backend after lwIP netif exists.
    bool bind_device(IEthernetDevice* device);
    void set_rx_wakeup_context(TaskHandle_t task_handle);
    bool bind_parp_eth_config(
        const cfg::EthConfigSection* config,
        pool::Ipv4PoolManager* pool_manager,
        std::span<const char* const> known_interfaces
    );
    bool bind_parp_usb_config(
        const cfg::UsbConfigSection* config,
        pool::Ipv4PoolManager* pool_manager,
        std::span<const char* const> known_interfaces
    );
    bool parp_status_snapshot(parp::ParpStatusSnapshot* out) const;
    bool emit_tx_frame_for_hook(const uint8_t* frame, size_t frame_size);

    bool init();
    bool apply_config(const Ipv4NetifConfig& config);
    void service();
    bool ready() const;
    bool status_snapshot(EthNetifStatusSnapshot* out) const;
    bool binding_snapshot(EthNetifBindingSnapshot* out) const;

private:
    struct State;
    friend err_t eth_linkoutput(struct netif* iface, struct pbuf* p);
    friend err_t eth_netif_init_fn(struct netif* iface);

    char iface_name0_ = 'e';
    char iface_name1_ = 't';
    uint8_t iface_num_ = 0u;
    std::string iface_name_text_{};
    std::unique_ptr<State> state_;
    IEthernetDevice* device_ = nullptr;
    std::unique_ptr<parp::InterfaceParpRuntime> parp_runtime_{};
    TaskHandle_t rx_wakeup_task_ = nullptr;
};

}  // namespace prf::net::eth
