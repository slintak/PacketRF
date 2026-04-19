#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

#include "coap/control_interface_service.hpp"
#include "firmware_profile.hpp"
#include "task_descriptor.hpp"

#include "coap/coap.hpp"
#include "config/config_store.hpp"
#include "config/pico_littlefs_backend.hpp"
#include "control/control_services.hpp"
#include "control/default_commands.hpp"
#include "control/exchange_service.hpp"
#include "control/interface_list_commands.hpp"
#include "crypto/control_commands.hpp"
#include "crypto/device_key_store.hpp"
#include "crypto/device_random_source.hpp"
#include "crypto/key_service.hpp"
#include "crypto/keyring_store.hpp"
#include "hal/device_identity.hpp"
#include "hal/gpio_pin.hpp"
#include "hal/spi_bus.hpp"
#include "hal/uart_stream_io.hpp"
#include "hal/usb/cdc_stream_io.hpp"
#include "hal/usb/ncm_device.hpp"
#include "hal/usb/ncm_eth_device_adapter.hpp"
#include "hal/wizchip/w5500_device.hpp"
#include "hal/wizchip/w5500_eth_device_adapter.hpp"
#include "net/dhcps/control_commands.hpp"
#include "net/eth/control_commands.hpp"
#include "net/eth/dhcp_binding_registry.hpp"
#include "net/eth/interface_stats_provider.hpp"
#include "net/eth/netif.hpp"
#include "net/interface_config.hpp"
#include "net/network_config_provider.hpp"
#include "net/network_task_runner.hpp"
#include "net/parp/route_policy_builder.hpp"
#include "net/parp/status.hpp"
#include "net/pool/control_commands.hpp"
#include "net/pool/pool_manager.hpp"
#include "net/routing_config.hpp"
#include "net/services/coap_service.hpp"
#include "net/services/coap_service_task_runner.hpp"
#include "npr/config.hpp"
#include "npr/control/control_commands.hpp"
#include "npr/phy/si4463_device.hpp"
#include "npr/runtime/network_bridge.hpp"
#include "npr/runtime/radio_task_runner.hpp"
#include "npr/runtime/runtime.hpp"
#include "serial/control_service.hpp"
#include "serial/control_service_task_runner.hpp"
#include "system/runtime_system_service.hpp"
#include "system/system_task_runner.hpp"
#include "system/task_health.hpp"

namespace app::runtime {

/**
 * \brief Control-interface clock adapter based on platform uptime.
 *
 * Control request/response envelopes need a monotonic time source. The runtime
 * intentionally maps this to uptime seconds instead of wall-clock time because
 * the firmware currently has no RTC/NTP dependency in early boot.
 */
class UptimeClock final : public prf::control::IClock {
public:
    /// Returns uptime seconds since boot.
    uint64_t unix_time_seconds() const override;
};

/**
 * \brief Device identity adapter exposed to the control interface.
 *
 * The adapter forwards RP2350 unique-id reads from HAL into the generic
 * control interface contract used by exchange and signing components.
 */
class PicoDeviceIdentity final : public prf::control::IDeviceIdentity {
public:
    /// Reads 8-byte unique identifier from hardware.
    bool read_unique_id_8(std::array<uint8_t, 8>* out_id) const override;
};

/**
 * \brief Rotating management nonce source used by signed write authorization.
 *
 * The nonce is generated from device randomness and rotated on a fixed uptime
 * interval. It intentionally provides bounded freshness only, not single-use
 * replay suppression.
 */
class RotatingNonceSource final : public prf::control::IManagementNonceSource {
public:
    explicit RotatingNonceSource(prf::control::IClock& clock) : clock_(clock) {}

    void set_random_source(prf::crypto::IRandomSource* random_source) { random_source_ = random_source; }
    bool prepare();
    bool snapshot(prf::control::NonceSnapshot* out_snapshot) const override;
    bool matches_current(std::span<const uint8_t> nonce) const override;

private:
    bool refresh_if_needed() const;

    prf::control::IClock& clock_;
    prf::crypto::IRandomSource* random_source_ = nullptr;
    mutable std::array<uint8_t, 12> nonce_{};
    mutable std::array<uint8_t, 8> boot_id_{};
    mutable uint64_t nonce_started_at_s_ = 0u;
    uint32_t rotation_period_s_ = 300u;
    mutable bool initialized_ = false;
};

/**
 * \brief Bootstrap gate state exposed to control/auth code.
 *
 * The service owns the boot-time bootstrap code and fixed runtime mode derived
 * from key storage state during application preparation.
 */
class BootstrapState final : public prf::crypto::IBootstrapService {
public:
    void set_random_source(prf::crypto::IRandomSource* random_source) { random_source_ = random_source; }
    bool prepare(bool bootstrap_required);
    bool bootstrap_required() const override { return bootstrap_required_; }
    bool current_bootstrap_code(uint8_t* out_code) const override;

private:
    prf::crypto::IRandomSource* random_source_ = nullptr;
    bool bootstrap_required_ = false;
    uint8_t bootstrap_code_ = 0u;
    bool initialized_ = false;
};

/**
 * \brief Owns config backend/store and all runtime section handles.
 *
 * This object centralizes config storage lifetime so all dependent services
 * receive stable section pointers during full firmware runtime.
 */
class AppConfigRuntime final {
public:
    /// Opens all required configuration sections for active runtime profile.
    bool prepare();

    /// Returns typed NPR section for radio slot 1.
    npr::cfg::NprConfigSection* npr1_section();
    /// Returns typed W5500 Ethernet section.
    prf::net::cfg::EthConfigSection* eth_section();
    /// Returns typed USB-NCM section.
    prf::net::cfg::UsbConfigSection* usb_section();
    /// Returns typed PPP section.
    prf::net::cfg::PppConfigSection* ppp_section();
    /// Returns typed global routing section.
    prf::net::cfg::RoutingConfigSection* routing_section();
    /// Returns all pool sections in fixed profile order.
    std::span<prf::net::pool::cfg::PoolConfigSection* const> pool_sections();
    /// Returns all DHCP server sections in fixed profile order.
    std::span<prf::net::dhcps::cfg::DhcpServerConfigSection* const> dhcp_server_sections();
    /// Returns optional device key store used by crypto bootstrap.
    prf::crypto::DeviceKeyStore* device_key_store();
    /// Returns backend shared with system status and keyring store.
    std::shared_ptr<prf::config::PicoLittleFsConfigBackend> config_backend() const;

private:
    /// Shared backend instance backing all typed config sections.
    std::shared_ptr<prf::config::PicoLittleFsConfigBackend> config_backend_{};
    /// Store facade used to open and commit typed sections.
    std::unique_ptr<prf::config::ConfigStore> config_store_{};
    /// NPR section for radio slot 1.
    std::unique_ptr<npr::cfg::NprConfigSection> npr1_config_section_{};
    /// W5500 interface config section.
    std::unique_ptr<prf::net::cfg::EthConfigSection> eth_config_section_{};
    /// USB-NCM interface config section.
    std::unique_ptr<prf::net::cfg::UsbConfigSection> usb_config_section_{};
    /// PPP interface config section.
    std::unique_ptr<prf::net::cfg::PppConfigSection> ppp_config_section_{};
    /// Global routing policy config section.
    std::unique_ptr<prf::net::cfg::RoutingConfigSection> routing_config_section_{};
    /// Pool config sections (`pool1..pool4`).
    std::array<std::unique_ptr<prf::net::pool::cfg::PoolConfigSection>, 4> pool_config_sections_{};
    /// Stable raw pointers used by APIs expecting span of section pointers.
    std::array<prf::net::pool::cfg::PoolConfigSection*, 4> pool_config_section_ptrs_{{nullptr, nullptr, nullptr, nullptr}};
    /// DHCP server config sections (`dhcps1..dhcps4`).
    std::array<std::unique_ptr<prf::net::dhcps::cfg::DhcpServerConfigSection>, 4> dhcp_server_config_sections_{};
    /// Stable raw pointers used by APIs expecting span of section pointers.
    std::array<prf::net::dhcps::cfg::DhcpServerConfigSection*, 4> dhcp_server_config_section_ptrs_{{nullptr, nullptr, nullptr, nullptr}};
    /// Entropy source used when creating device key store.
    prf::crypto::DeviceRandomSource device_random_source_{};
    /// Device key store used by crypto runtime init.
    std::unique_ptr<prf::crypto::DeviceKeyStore> device_key_store_{};
    /// One-shot guard for `prepare()`.
    bool initialized_ = false;
};

/**
 * \brief Owns radio slot 1 HAL wiring and SI4463 adapter struct.
 *
 * The runtime keeps pin and SPI ownership local so NPR task startup receives
 * only a validated HAL view.
 */
class Radio1HalRuntime final {
public:
    /// Initializes SPI bus and binds GPIO pins into SI4463 HAL struct.
    bool prepare();
    /// Returns prepared HAL descriptor for NPR runtime.
    npr::rf::Si4463Hal* hal();

private:
    /// Shared SPI bus used by slot-1 SI4463.
    prf::hal::SpiBus radio_spi_bus_{};
    /// Radio SPI SCK pin.
    prf::hal::GpioPin radio_spi_sck_{PRF_RADIO_SPI_SCK_PIN};
    /// Radio SPI MOSI pin.
    prf::hal::GpioPin radio_spi_mosi_{PRF_RADIO_SPI_MOSI_PIN};
    /// Radio SPI MISO pin.
    prf::hal::GpioPin radio_spi_miso_{PRF_RADIO_SPI_MISO_PIN};
    /// Radio chip-select pin for slot 1.
    prf::hal::GpioPin radio1_cs_pin_{PRF_RADIO1_CS_PIN};
    /// Optional chip-select pin for slot 2 on shared SPI bus; kept high when unused.
    prf::hal::GpioPin radio2_cs_pin_{PRF_RADIO2_CS_PIN};
    /// Radio IRQ pin for slot 1.
    prf::hal::GpioPin radio1_nirq_pin_{PRF_RADIO1_NIRQ_PIN};
    /// Radio GPIO0 pin for slot 1.
    prf::hal::GpioPin radio1_gpio0_pin_{PRF_RADIO1_GPIO0_PIN};
    /// Radio GPIO1 pin for slot 1.
    prf::hal::GpioPin radio1_gpio1_pin_{PRF_RADIO1_GPIO1_PIN};
    /// Radio shutdown pin for slot 1.
    prf::hal::GpioPin radio1_sdn_pin_{PRF_RADIO1_SDN_PIN};
    /// Prepared HAL descriptor injected into NPR task runner.
    npr::rf::Si4463Hal radio1_hal_{};
    /// One-shot guard for `prepare()`.
    bool initialized_ = false;
};

/**
 * \brief Single application composition root used by firmware bootstrap.
 *
 * `AppRuntime` owns the startup graph and all long-lived runtime services.
 * It replaces historical scenario classes and keeps one explicit ownership tree
 * for transport, control, system, and radio layers.
 */
class AppRuntime final {
public:
    /// Returns singleton runtime instance.
    static AppRuntime& instance();

    /// Returns short profile name used in boot logs.
    const char* profile_name() const;
    /// Executes one-shot startup preparation before task creation.
    bool prepare();
    /// Returns static task table built during construction.
    std::span<const TaskDescriptor> tasks() const;

private:
    /// Periodic hook attached to system task for bootstrap reminders.
    static void system_periodic_hook(void* user_ctx, uint64_t now_ms);
    /// Emits throttled bootstrap reminder log while the device is unowned.
    void maybe_log_bootstrap_reminder(uint64_t now_ms);
    /// Publishes bootstrap code onto dedicated board LEDs when the profile provides them.
    void maybe_publish_bootstrap_leds();
    /// Writes the 4-bit bootstrap code to GPIO8..GPIO11, MSB first.
    void write_bootstrap_leds(uint8_t bootstrap_code);

    /// Builds object graph and static task descriptors.
    AppRuntime();

    /// Deferred callback executed from system task for device-key initialization.
    static bool deferred_crypto_init(void* user_ctx);

    /// Configures transport adapters (USB-NCM/W5500) before network bootstrap.
    bool prepare_transport_devices();
    /// Wires pool/DHCP/network provider integration for network task.
    bool prepare_network_services();
    /// Builds interface/control command contributors and publishes command table.
    bool prepare_control_interface();
    /// Initializes keyring/key-service policy and deferred crypto hook.
    bool prepare_crypto();

    /// Connectivity bridge consumed by system task LED policy.
    class NprConnectivityStateSource final : public prf::system::IConnectivityStateSource {
    public:
        explicit NprConnectivityStateSource(npr::rf::NprRuntime& runtime) : runtime_(runtime) {}
        /// Returns NPR link state.
        bool link_connected() const override;
        /// Returns lwIP readiness state.
        bool network_ready() const override;

    private:
        /// NPR runtime used to query link state.
        npr::rf::NprRuntime& runtime_;
    };

    /// Adapter that exports Ethernet runtime counters/status to control APIs.
    class EthRuntimeStatsSource final
        : public prf::net::eth::IEthNetifStatsSource
        , public prf::net::parp::IParpStatusSource {
    public:
        explicit EthRuntimeStatsSource(const prf::net::eth::EthNetifRuntime& runtime) : runtime_(runtime) {}
        /// Returns Ethernet status snapshot for `/interface/*/status`.
        bool status_snapshot(prf::net::eth::EthNetifStatusSnapshot* out) const override;
        /// Returns PARP status snapshot for `/interface/*/parp`.
        bool status_snapshot(prf::net::parp::ParpStatusSnapshot* out) const override;

    private:
        /// Bound runtime queried for snapshots.
        const prf::net::eth::EthNetifRuntime& runtime_;
    };

    /// FreeRTOS handle slot for system task.
    TaskHandle_t system_task_handle_ = nullptr;
    /// FreeRTOS handle slot for network task.
    TaskHandle_t network_task_handle_ = nullptr;
    /// FreeRTOS handle slot for control serial task.
    TaskHandle_t control_task_handle_ = nullptr;
    /// FreeRTOS handle slot for CoAP task.
    TaskHandle_t coap_task_handle_ = nullptr;
    /// FreeRTOS handle slot for radio slot 1 task.
    TaskHandle_t radio1_task_handle_ = nullptr;
    /// FreeRTOS handle slot for radio slot 2 task (reserved).
    TaskHandle_t radio2_task_handle_ = nullptr;

    /// Shared NPR runtime singleton for slot 1.
    npr::rf::NprRuntime& npr_runtime_;
    /// Radio1 stage telemetry published by NPR radio task runner.
    std::atomic<uint8_t> radio1_stage_{};
    /// Deferred reboot flag controlled via control interface.
    std::atomic_bool reboot_pending_{};
    /// Reboot deadline timestamp in milliseconds.
    std::atomic<uint64_t> reboot_due_ms_{};

    /// Task bindings exported to system status telemetry.
    std::array<prf::system::RuntimeTaskBinding, 6> system_task_bindings_;
    /// Shared heartbeat monitor used for watchdog gating.
    prf::system::TaskHealthMonitor task_health_monitor_{2500u};
    /// System telemetry and reboot controller implementation.
    prf::system::RuntimeSystemService system_status_service_;

    /// Monotonic clock for control exchange metadata.
    UptimeClock mgmt_clock_{};
    /// Device-id provider for control exchange metadata.
    PicoDeviceIdentity mgmt_device_identity_{};
    /// Core control exchange service (request dispatch/signing envelope).
    prf::control::ExchangeService control_exchange_service_;
    /// CoAP endpoint table adapter for control interface requests.
    prf::coap::ControlInterfaceService control_interface_service_;

    AppConfigRuntime config_runtime_;
    std::unique_ptr<prf::crypto::KeyringStore> crypto_keyring_{};
    std::unique_ptr<prf::crypto::KeyService> crypto_key_service_{};
    prf::crypto::DeviceRandomSource mgmt_random_source_{};
    RotatingNonceSource nonce_source_{mgmt_clock_};
    BootstrapState bootstrap_state_{};
    prf::crypto::CryptoControlCommands crypto_control_commands_{};
    bool bootstrap_mode_ = false;
    uint64_t last_bootstrap_warning_ms_ = 0u;
    bool crypto_device_keys_ready_ = false;
    /// Dedicated bootstrap LEDs present on RF Baseboard, absent on Pico 2 profile.
    std::array<prf::hal::GpioPin, 4> bootstrap_led_pins_{{
        prf::hal::GpioPin(8u),
        prf::hal::GpioPin(9u),
        prf::hal::GpioPin(10u),
        prf::hal::GpioPin(11u),
    }};
    Radio1HalRuntime radio1_hal_runtime_{};

    npr::rf::NprRuntimeStatsSource npr_stats_source_;
    npr::rf::NprNetworkBridge npr_network_bridge_;
    prf::hal::usb::NcmEthDeviceAdapter usb_eth_device_{prf::usb::ncm::default_device()};
    prf::net::eth::EthNetifRuntime usb_netif_runtime_{"us0"};
    prf::hal::SpiBus eth_spi_bus_{};
    prf::hal::wizchip::W5500Device w5500_device_{};
    prf::hal::wizchip::W5500EthDeviceAdapter w5500_eth_device_{w5500_device_};
    prf::net::eth::EthNetifRuntime eth_netif_runtime_{"et1"};
    std::array<prf::net::EthernetLikeRuntimeBinding, 2> eth_like_runtime_bindings_{{
        {"us0", &usb_netif_runtime_},
        {"et1", &eth_netif_runtime_},
    }};
    prf::net::eth::EthRuntimeBindingSource usb_binding_source_{usb_netif_runtime_};
    prf::net::eth::EthRuntimeBindingSource eth_binding_source_{eth_netif_runtime_};
    prf::net::pool::Ipv4PoolManager pool_manager_{};
    prf::net::eth::DhcpBindingRegistry dhcp_interface_binding_registry_{};
    prf::net::dhcps::DhcpServerManager dhcp_server_manager_{};
    prf::net::CombinedNetworkConfigProvider network_config_provider_{npr_network_bridge_};
    prf::net::parp::ParpRoutePolicyBuilder parp_route_policy_builder_{};
    EthRuntimeStatsSource usb_stats_source_{usb_netif_runtime_};
    EthRuntimeStatsSource eth_stats_source_{eth_netif_runtime_};
    std::unique_ptr<npr::rf::NprControlCommands> npr_control_commands_{};
    std::array<std::unique_ptr<prf::net::eth::IEthernetControlCommands>, 2> eth_control_commands_{};
    std::unique_ptr<prf::net::pool::PoolControlCommands> pool_control_commands_{};
    std::unique_ptr<prf::net::dhcps::DhcpServerControlCommands> dhcp_server_control_commands_{};
    std::array<const char*, 3> control_iface_names_{{nullptr, nullptr, nullptr}};
    std::unique_ptr<prf::control::InterfaceListCommands> interface_list_commands_{};
    std::array<prf::control::CommandDescriptor, prf::control::kDefaultCommandCount + 14> control_commands_{};
    std::array<prf::control::CommandDescriptor, prf::control::kDefaultCommandCount> base_control_commands_{};

#if PRF_CONTROL_ON_UART
    prf::hal::UartStreamIo control_stream_io_{};
#else
    prf::usb::cdc::TinyUsbCdcIo control_usb_cdc_backend_{};
    prf::hal::usb::CdcStreamIo control_stream_io_{control_usb_cdc_backend_};
#endif
    prf::serial::ControlService control_serial_service_{control_exchange_service_, control_stream_io_};

    prf::coap::Server coap_server_;
    prf::net::CoapService coap_service_;

    NprConnectivityStateSource connectivity_state_source_;
    prf::system::SystemTaskRunner system_task_runner_;
    prf::net::NetworkTaskRunner network_task_runner_;
    prf::serial::ControlServiceTaskRunner control_service_task_runner_;
    prf::net::CoapServiceTaskRunner coap_service_task_runner_;
    npr::rf::NprRadioTaskRunner radio1_task_runner_;

    /// Static task descriptor table assembled in constructor.
    std::array<TaskDescriptor, profile::kMaxRuntimeTasks> tasks_{};
    /// Number of active task descriptors in `tasks_`.
    size_t task_count_ = 0u;
};

}  // namespace app::runtime
