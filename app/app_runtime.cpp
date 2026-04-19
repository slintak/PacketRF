#include "app_runtime.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

#include "hal/spi_bus.hpp"
#include "hal/time.hpp"
#include "logger/logger.hpp"
#include "net/lwip/runtime.hpp"

namespace {

constexpr uint32_t kSystemRebootDelayMs = 600u;
constexpr uint64_t kBootstrapReminderPeriodMs = 5000u;

void* select_w5500_spi_controller() {
#if defined(PRF_W5500_SPI_CONTROLLER) && (PRF_W5500_SPI_CONTROLLER == 1)
    return prf::hal::SpiBus::controller1();
#else
    return prf::hal::SpiBus::controller0();
#endif
}

bool derive_runtime_mac(const uint8_t iface_index, std::array<uint8_t, 6>* const out_mac) {
    if (out_mac == nullptr) {
        return false;
    }
    std::array<uint8_t, 8> unique_id{};
    if (!prf::hal::device::read_unique_id_8(&unique_id)) {
        return false;
    }
    // Locally administered MAC (LAA), unicast
    (*out_mac)[0] = 0x02u;  // 00000010 = LAA
    (*out_mac)[1] = unique_id[0];
    (*out_mac)[2] = unique_id[1];
    (*out_mac)[3] = unique_id[2];
    (*out_mac)[4] = unique_id[3];
    (*out_mac)[5] = unique_id[4] + iface_index;
    return true;
}

}  // namespace

namespace app::runtime {

uint64_t UptimeClock::unix_time_seconds() const {
    return prf::hal::time::now_ms() / 1000u;
}

bool PicoDeviceIdentity::read_unique_id_8(std::array<uint8_t, 8>* const out_id) const {
    return prf::hal::device::read_unique_id_8(out_id);
}

bool RotatingNonceSource::prepare() {
    initialized_ = false;
    if (random_source_ == nullptr) {
        return false;
    }
    if (!random_source_->fill(boot_id_.data(), boot_id_.size()) || !random_source_->fill(nonce_.data(), nonce_.size())) {
        return false;
    }
    nonce_started_at_s_ = clock_.unix_time_seconds();
    initialized_ = true;
    return true;
}

bool RotatingNonceSource::refresh_if_needed() const {
    if (!initialized_ || random_source_ == nullptr) {
        return false;
    }
    const uint64_t now_s = clock_.unix_time_seconds();
    if (now_s < nonce_started_at_s_ || (now_s - nonce_started_at_s_) < rotation_period_s_) {
        return true;
    }
    if (!random_source_->fill(nonce_.data(), nonce_.size())) {
        return false;
    }
    nonce_started_at_s_ = now_s;
    return true;
}

bool RotatingNonceSource::snapshot(prf::control::NonceSnapshot* const out_snapshot) const {
    if (out_snapshot == nullptr || !refresh_if_needed()) {
        return false;
    }
    const uint64_t now_s = clock_.unix_time_seconds();
    const uint64_t age_s = now_s >= nonce_started_at_s_ ? (now_s - nonce_started_at_s_) : 0u;
    *out_snapshot = prf::control::NonceSnapshot{
        .nonce = nonce_,
        .boot_id = boot_id_,
        .valid_for_s = static_cast<uint32_t>(age_s >= rotation_period_s_ ? 0u : rotation_period_s_ - age_s),
        .rotation_period_s = rotation_period_s_,
    };
    return true;
}

bool RotatingNonceSource::matches_current(const std::span<const uint8_t> nonce) const {
    if (nonce.size() != nonce_.size() || !refresh_if_needed()) {
        return false;
    }
    return std::equal(nonce.begin(), nonce.end(), nonce_.begin());
}

bool BootstrapState::prepare(const bool bootstrap_required) {
    bootstrap_required_ = bootstrap_required;
    initialized_ = false;
    bootstrap_code_ = 0u;
    if (!bootstrap_required_) {
        initialized_ = true;
        return true;
    }
    if (random_source_ == nullptr) {
        return false;
    }
    uint8_t raw = 0u;
    for (size_t attempt = 0; attempt < 16u; ++attempt) {
        if (!random_source_->fill(&raw, 1u)) {
            return false;
        }
        bootstrap_code_ = static_cast<uint8_t>(raw & 0x0Fu);
        if (bootstrap_code_ != 0u) {
            initialized_ = true;
            return true;
        }
    }
    bootstrap_code_ = static_cast<uint8_t>((raw % 15u) + 1u);
    initialized_ = true;
    return true;
}

bool BootstrapState::current_bootstrap_code(uint8_t* const out_code) const {
    if (!initialized_ || out_code == nullptr) {
        return false;
    }
    *out_code = bootstrap_code_;
    return true;
}

bool AppConfigRuntime::prepare() {
    if (initialized_) {
        return npr1_config_section_ != nullptr && npr1_config_section_->valid();
    }
    initialized_ = true;

    config_backend_ = std::make_shared<prf::config::PicoLittleFsConfigBackend>();
    if (!config_backend_->valid()) {
        PRF_LOG_WARNING("config: backend invalid, config will use defaults");
    }
    config_store_ = std::make_unique<prf::config::ConfigStore>(config_backend_);

    npr1_config_section_ = std::make_unique<npr::cfg::NprConfigSection>(npr::cfg::NprConfigSection::open(
        *config_store_,
        profile::kNpr1SectionName
    ));
    if (!npr1_config_section_ || !npr1_config_section_->valid()) {
        PRF_LOG_ERROR("config: failed to open section '%s'", profile::kNpr1SectionName);
        return false;
    }

    eth_config_section_ = std::make_unique<prf::net::cfg::EthConfigSection>(prf::net::cfg::EthConfigSection::open(
        *config_store_,
        profile::kEthSectionName
    ));
    if (!eth_config_section_ || !eth_config_section_->valid()) {
        PRF_LOG_ERROR("config: failed to open section '%s'", profile::kEthSectionName);
        return false;
    }

    usb_config_section_ = std::make_unique<prf::net::cfg::UsbConfigSection>(prf::net::cfg::UsbConfigSection::open(
        *config_store_,
        profile::kUsbSectionName
    ));
    if (!usb_config_section_ || !usb_config_section_->valid()) {
        PRF_LOG_ERROR("config: failed to open section '%s'", profile::kUsbSectionName);
        return false;
    }

    ppp_config_section_ = std::make_unique<prf::net::cfg::PppConfigSection>(prf::net::cfg::PppConfigSection::open(
        *config_store_,
        profile::kPppSectionName
    ));
    if (!ppp_config_section_ || !ppp_config_section_->valid()) {
        PRF_LOG_ERROR("config: failed to open section '%s'", profile::kPppSectionName);
        return false;
    }

    routing_config_section_ = std::make_unique<prf::net::cfg::RoutingConfigSection>(prf::net::cfg::RoutingConfigSection::open(
        *config_store_,
        profile::kRoutingSectionName
    ));
    if (!routing_config_section_ || !routing_config_section_->valid()) {
        PRF_LOG_ERROR("config: failed to open section '%s'", profile::kRoutingSectionName);
        return false;
    }

    for (size_t i = 0; i < profile::kPoolSectionNames.size(); ++i) {
        pool_config_sections_[i] = std::make_unique<prf::net::pool::cfg::PoolConfigSection>(prf::net::pool::cfg::PoolConfigSection::open(
            *config_store_,
            profile::kPoolSectionNames[i]
        ));
        if (!pool_config_sections_[i] || !pool_config_sections_[i]->valid()) {
            PRF_LOG_ERROR("config: failed to open section '%s'", profile::kPoolSectionNames[i]);
            return false;
        }
    }
    for (size_t i = 0; i < profile::kDhcpServerSectionNames.size(); ++i) {
        dhcp_server_config_sections_[i] =
            std::make_unique<prf::net::dhcps::cfg::DhcpServerConfigSection>(prf::net::dhcps::cfg::DhcpServerConfigSection::open(
                *config_store_,
                profile::kDhcpServerSectionNames[i]
            ));
        if (!dhcp_server_config_sections_[i] || !dhcp_server_config_sections_[i]->valid()) {
            PRF_LOG_ERROR("config: failed to open section '%s'", profile::kDhcpServerSectionNames[i]);
            return false;
        }
    }

    device_key_store_ = std::make_unique<prf::crypto::DeviceKeyStore>(config_backend_, device_random_source_);
    PRF_LOG_INFO("config: section '%s' ready", profile::kNpr1SectionName);
    return true;
}

npr::cfg::NprConfigSection* AppConfigRuntime::npr1_section() {
    return npr1_config_section_.get();
}

prf::net::cfg::EthConfigSection* AppConfigRuntime::eth_section() {
    return eth_config_section_.get();
}

prf::net::cfg::UsbConfigSection* AppConfigRuntime::usb_section() {
    return usb_config_section_.get();
}

prf::net::cfg::PppConfigSection* AppConfigRuntime::ppp_section() {
    return ppp_config_section_.get();
}

prf::net::cfg::RoutingConfigSection* AppConfigRuntime::routing_section() {
    return routing_config_section_.get();
}

std::span<prf::net::pool::cfg::PoolConfigSection* const> AppConfigRuntime::pool_sections() {
    for (size_t i = 0; i < pool_config_sections_.size(); ++i) {
        pool_config_section_ptrs_[i] = pool_config_sections_[i].get();
    }
    return std::span<prf::net::pool::cfg::PoolConfigSection* const>(pool_config_section_ptrs_.data(), pool_config_section_ptrs_.size());
}

std::span<prf::net::dhcps::cfg::DhcpServerConfigSection* const> AppConfigRuntime::dhcp_server_sections() {
    for (size_t i = 0; i < dhcp_server_config_sections_.size(); ++i) {
        dhcp_server_config_section_ptrs_[i] = dhcp_server_config_sections_[i].get();
    }
    return std::span<prf::net::dhcps::cfg::DhcpServerConfigSection* const>(
        dhcp_server_config_section_ptrs_.data(),
        dhcp_server_config_section_ptrs_.size()
    );
}

prf::crypto::DeviceKeyStore* AppConfigRuntime::device_key_store() {
    return device_key_store_.get();
}

std::shared_ptr<prf::config::PicoLittleFsConfigBackend> AppConfigRuntime::config_backend() const {
    return config_backend_;
}

bool Radio1HalRuntime::prepare() {
    if (initialized_) {
        return true;
    }

    prf::hal::SpiBus::Config spi_cfg{};
    spi_cfg.controller = prf::hal::SpiBus::controller0();
    spi_cfg.baudrate_hz = 10'000'000u;
    spi_cfg.sck_pin = &radio_spi_sck_;
    spi_cfg.mosi_pin = &radio_spi_mosi_;
    spi_cfg.miso_pin = &radio_spi_miso_;
    PRF_LOG_INFO(
        "boot: radio1 spi config spi=%s sck=%u mosi=%u miso=%u cs1=%u cs2=%u baud=%lu",
        "spi0",
        static_cast<unsigned>(radio_spi_sck_.number()),
        static_cast<unsigned>(radio_spi_mosi_.number()),
        static_cast<unsigned>(radio_spi_miso_.number()),
        static_cast<unsigned>(radio1_cs_pin_.number()),
        static_cast<unsigned>(radio2_cs_pin_.number()),
        static_cast<unsigned long>(spi_cfg.baudrate_hz)
    );
    if (!radio_spi_bus_.init(spi_cfg)) {
        PRF_LOG_ERROR(
            "boot: radio1 spi init failed sck=%u mosi=%u miso=%u",
            static_cast<unsigned>(radio_spi_sck_.number()),
            static_cast<unsigned>(radio_spi_mosi_.number()),
            static_cast<unsigned>(radio_spi_miso_.number())
        );
        return false;
    }

    // Shared SPI setups can have multiple radio-capable modules physically connected.
    // Keep secondary CS deasserted so only radio1 can ever drive shared MISO during init.
    if (radio2_cs_pin_.valid() && radio2_cs_pin_.number() != radio1_cs_pin_.number()) {
        if (!radio2_cs_pin_.configure_output(true)) {
            PRF_LOG_ERROR("boot: radio2 cs park failed cs2=%u", static_cast<unsigned>(radio2_cs_pin_.number()));
            return false;
        }
    }

    radio1_hal_.spi_bus = &radio_spi_bus_;
    radio1_hal_.cs_pin = &radio1_cs_pin_;
    radio1_hal_.nirq_pin = &radio1_nirq_pin_;
    radio1_hal_.gpio0_pin = &radio1_gpio0_pin_;
    radio1_hal_.gpio1_pin = &radio1_gpio1_pin_;
    radio1_hal_.sdn_pin = &radio1_sdn_pin_;

    initialized_ = true;
    return true;
}

npr::rf::Si4463Hal* Radio1HalRuntime::hal() {
    return &radio1_hal_;
}

bool AppRuntime::NprConnectivityStateSource::link_connected() const {
    return runtime_.link_connected();
}

bool AppRuntime::NprConnectivityStateSource::network_ready() const {
    return prf::net::LwipRuntime::instance().ipv4_ready();
}

bool AppRuntime::EthRuntimeStatsSource::status_snapshot(prf::net::eth::EthNetifStatusSnapshot* const out) const {
    if (out == nullptr) {
        return false;
    }
    return runtime_.status_snapshot(out);
}

bool AppRuntime::EthRuntimeStatsSource::status_snapshot(prf::net::parp::ParpStatusSnapshot* const out) const {
    if (out == nullptr) {
        return false;
    }
    return runtime_.parp_status_snapshot(out);
}

AppRuntime& AppRuntime::instance() {
    static AppRuntime runtime{};
    return runtime;
}

AppRuntime::AppRuntime()
    : npr_runtime_(npr::rf::NprRuntime::instance()),
      radio1_stage_(static_cast<uint8_t>(prf::system::SystemTaskRunner::RadioStage::Boot)),
      reboot_pending_(false),
      reboot_due_ms_(0u),
      system_task_bindings_{{
          {"system", &system_task_handle_},
          {"network", &network_task_handle_},
          {"control", &control_task_handle_},
          {"coap", &coap_task_handle_},
          {"radio1", &radio1_task_handle_},
          {"radio2", &radio2_task_handle_},
      }},
      system_status_service_(
          std::span<const prf::system::RuntimeTaskBinding>(system_task_bindings_.data(), system_task_bindings_.size()),
          kSystemRebootDelayMs
      ),
      control_exchange_service_(mgmt_clock_, mgmt_device_identity_),
      control_interface_service_(control_exchange_service_),
      npr_stats_source_(npr_runtime_),
      npr_network_bridge_(npr_runtime_),
      coap_server_(control_interface_service_.endpoints()),
      coap_service_(coap_server_),
      connectivity_state_source_(npr_runtime_),
      system_task_runner_(
          &system_task_handle_,
          &network_task_handle_,
          &control_task_handle_,
          &coap_task_handle_,
          &radio1_task_handle_,
          &radio2_task_handle_,
          nullptr,
          radio1_stage_,
          system_status_service_,
          connectivity_state_source_,
          task_health_monitor_
      ),
      network_task_runner_(
          network_config_provider_,
          npr_network_bridge_,
          &parp_route_policy_builder_,
          std::span<const prf::net::EthernetLikeRuntimeBinding>(eth_like_runtime_bindings_.data(), eth_like_runtime_bindings_.size()),
          &pool_manager_,
          &dhcp_server_manager_,
          &task_health_monitor_,
          prf::system::TaskHealthTaskId::Network
      ),
      control_service_task_runner_(
          control_serial_service_,
          &task_health_monitor_,
          prf::system::TaskHealthTaskId::Control
      ),
      coap_service_task_runner_(
          coap_service_,
          static_cast<uint16_t>(NET_COAP_PORT),
          &task_health_monitor_,
          prf::system::TaskHealthTaskId::Coap
      ),
      radio1_task_runner_(
          npr_runtime_,
          radio1_stage_,
          &task_health_monitor_,
          prf::system::TaskHealthTaskId::Radio1
      ) {
    nonce_source_.set_random_source(&mgmt_random_source_);
    bootstrap_state_.set_random_source(&mgmt_random_source_);
    crypto_control_commands_.set_bootstrap_service(&bootstrap_state_);
    system_task_runner_.set_periodic_hook(&AppRuntime::system_periodic_hook, this);

    // Watchdog policy: mark mandatory tasks for current profile.
    const uint64_t startup_ms = prf::hal::time::now_ms();
    task_health_monitor_.set_required(prf::system::TaskHealthTaskId::System, true, startup_ms);
    task_health_monitor_.set_required(prf::system::TaskHealthTaskId::Network, true, startup_ms);
    task_health_monitor_.set_required(prf::system::TaskHealthTaskId::Control, true, startup_ms);
    task_health_monitor_.set_required(prf::system::TaskHealthTaskId::Coap, true, startup_ms);
    task_health_monitor_.set_required(prf::system::TaskHealthTaskId::Radio1, profile::kEnableRadio1, startup_ms);
    task_health_monitor_.set_required(prf::system::TaskHealthTaskId::Radio2, false, startup_ms);
    task_health_monitor_.set_required(prf::system::TaskHealthTaskId::Pppos, profile::kEnablePppos, startup_ms);

    // Static task table: fixed startup order and explicit priorities/stacks.
    size_t idx = 0u;
    tasks_[idx++] = make_task_descriptor(
        "system",
        system_task_runner_,
        profile::kSystemTaskStackWords,
        tskIDLE_PRIORITY + 2,
        &system_task_handle_,
        kPreferredCore0
    );
    tasks_[idx++] = make_task_descriptor(
        "network",
        network_task_runner_,
        profile::kNetworkTaskStackWords,
        tskIDLE_PRIORITY + 3,
        &network_task_handle_,
        kPreferredCore0
    );
    tasks_[idx++] = make_task_descriptor(
        "control",
        control_service_task_runner_,
        profile::kControlTaskStackWords,
        tskIDLE_PRIORITY + 3,
        &control_task_handle_,
        kPreferredCore0
    );
    tasks_[idx++] = make_task_descriptor(
        "coap",
        coap_service_task_runner_,
        profile::kCoapTaskStackWords,
        tskIDLE_PRIORITY + 3,
        &coap_task_handle_,
        kPreferredCore0
    );
    if (profile::kEnableRadio1) {
        // Radio slot 1 task is profile-driven and can be disabled at compile time.
        tasks_[idx++] = make_task_descriptor(
            "radio1",
            radio1_task_runner_,
            profile::kRadio1TaskStackWords,
            tskIDLE_PRIORITY + 4,
            &radio1_task_handle_,
            kPreferredCore1
        );
    }
    task_count_ = idx;
}

const char* AppRuntime::profile_name() const {
    return profile::kProfileName;
}

bool AppRuntime::prepare_transport_devices() {
    prf::hal::wizchip::W5500Device::Config w5500_hal_cfg{};
    w5500_hal_cfg.spi_bus = &eth_spi_bus_;
    w5500_hal_cfg.spi_controller = select_w5500_spi_controller();
    w5500_hal_cfg.spi_baudrate_hz = 20'000'000u;
    w5500_hal_cfg.sck_pin = PRF_W5500_SCK_PIN;
    w5500_hal_cfg.mosi_pin = PRF_W5500_MOSI_PIN;
    w5500_hal_cfg.miso_pin = PRF_W5500_MISO_PIN;
    w5500_hal_cfg.cs_pin = PRF_W5500_CS_PIN;
    w5500_hal_cfg.int_pin = PRF_W5500_INT_PIN;
    w5500_hal_cfg.rst_pin = PRF_W5500_RST_PIN;
    w5500_hal_cfg.use_dma = true;
    prf::hal::wizchip::W5500Device::RuntimeConfig w5500_runtime_cfg{};
    if (config_runtime_.eth_section() != nullptr && config_runtime_.eth_section()->valid()) {
        const std::string configured_mac = config_runtime_.eth_section()->get<prf::net::cfg::EthMac>();
        std::array<uint8_t, 6> parsed_mac{};
        if (!configured_mac.empty() && prf::net::cfg::parse_mac_address(configured_mac, &parsed_mac)) {
            w5500_runtime_cfg.mac_address = parsed_mac;
        } else {
            std::array<uint8_t, 6> derived_mac{};
            if (derive_runtime_mac(1u, &derived_mac)) {
                w5500_runtime_cfg.mac_address = derived_mac;
            }
        }
    }
    w5500_eth_device_.configure(w5500_hal_cfg, w5500_runtime_cfg);

    if (profile::kEnableUsbNcm && !usb_netif_runtime_.bind_device(&usb_eth_device_)) {
        PRF_LOG_ERROR("usb: failed to bind NCM backend");
        return false;
    }
    if (profile::kEnableW5500 && !eth_netif_runtime_.bind_device(&w5500_eth_device_)) {
        PRF_LOG_ERROR("eth: failed to bind W5500 backend");
        return false;
    }
    return true;
}

bool AppRuntime::prepare_network_services() {
    const auto register_dhcp_binding =
        [this](const std::string_view iface_name, const auto* const cfg, const auto* const source) -> bool {
        if (!dhcp_interface_binding_registry_.register_interface(iface_name, cfg, source)) {
            PRF_LOG_ERROR(
                "dhcp binding registry: failed to register %.*s",
                static_cast<int>(iface_name.size()),
                iface_name.data()
            );
            return false;
        }
        return true;
    };

    if (profile::kEnableUsbNcm && !register_dhcp_binding("us0", config_runtime_.usb_section(), &usb_binding_source_)) {
        return false;
    }
    if (profile::kEnableW5500 && !register_dhcp_binding("et1", config_runtime_.eth_section(), &eth_binding_source_)) {
        return false;
    }

    if (!pool_manager_.init(config_runtime_.pool_sections())) {
        PRF_LOG_ERROR("pool manager init failed");
        return false;
    }
    if (!dhcp_server_manager_.init(config_runtime_.dhcp_server_sections(), pool_manager_, dhcp_interface_binding_registry_)) {
        PRF_LOG_ERROR("dhcp server manager init failed");
        return false;
    }

    npr_network_bridge_.set_npr_config(config_runtime_.npr1_section());
    network_config_provider_.set_eth_config(config_runtime_.eth_section());
    network_config_provider_.set_usb_config(config_runtime_.usb_section());
    network_config_provider_.set_ppp_config(config_runtime_.ppp_section());
    network_config_provider_.set_routing_config(config_runtime_.routing_section());
    network_config_provider_.set_pool_manager(&pool_manager_);
    parp_route_policy_builder_.set_eth_config(config_runtime_.eth_section());
    parp_route_policy_builder_.set_usb_config(config_runtime_.usb_section());
    parp_route_policy_builder_.set_pool_manager(&pool_manager_);
    npr_runtime_.set_pool_source_sink(&pool_manager_);
    npr_runtime_.set_pool_manager(&pool_manager_);
    return true;
}

bool AppRuntime::prepare_control_interface() {
    base_control_commands_ = prf::control::make_default_commands();
    size_t command_index = 0u;
    for (const auto& command : base_control_commands_) {
        control_commands_[command_index++] = command;
    }

    const auto should_publish_crypto_command = [this](const prf::control::CommandDescriptor& command) {
        const std::string_view path = command.path != nullptr ? std::string_view(command.path) : std::string_view{};
        if (bootstrap_mode_) {
            return path == "/crypto/schema" || path == "/crypto/device" || path == "/crypto/bootstrap/status" ||
                   path == "/crypto/bootstrap/install";
        }
        return !path.starts_with("/crypto/bootstrap/");
    };
    for (const auto& command : crypto_control_commands_.descriptors()) {
        if (should_publish_crypto_command(command)) {
            control_commands_[command_index++] = command;
        }
    }

    if (!bootstrap_mode_) {
        npr_control_commands_ = std::make_unique<npr::rf::NprControlCommands>(npr_stats_source_, *config_runtime_.npr1_section(), "np2");
        if (profile::kEnableUsbNcm) {
            eth_control_commands_[0] = std::make_unique<prf::net::eth::EthernetControlCommands<prf::net::cfg::UsbConfigSection>>(
                usb_stats_source_,
                *config_runtime_.usb_section(),
                "us0",
                "usb",
                &usb_stats_source_
            );
        }
        if (profile::kEnableW5500) {
            eth_control_commands_[1] = std::make_unique<prf::net::eth::EthernetControlCommands<prf::net::cfg::EthConfigSection>>(
                eth_stats_source_,
                *config_runtime_.eth_section(),
                "et1",
                "eth",
                &eth_stats_source_
            );
        }

        pool_control_commands_ = std::make_unique<prf::net::pool::PoolControlCommands>(pool_manager_, config_runtime_.pool_sections());
        dhcp_server_control_commands_ =
            std::make_unique<prf::net::dhcps::DhcpServerControlCommands>(dhcp_server_manager_, config_runtime_.dhcp_server_sections());

        control_iface_names_.fill(nullptr);
        control_iface_names_[0] = npr_control_commands_->iface_name();
        size_t name_index = 1u;
        for (const auto& handler : eth_control_commands_) {
            if (handler != nullptr && name_index < control_iface_names_.size()) {
                control_iface_names_[name_index++] = handler->iface_name();
            }
        }
        interface_list_commands_ =
            std::make_unique<prf::control::InterfaceListCommands>(std::span<const char* const>(control_iface_names_.data(), name_index));

        for (const auto& command : interface_list_commands_->descriptors()) {
            control_commands_[command_index++] = command;
        }
        for (const auto& command : npr_control_commands_->descriptors()) {
            control_commands_[command_index++] = command;
        }
        for (const auto& handler : eth_control_commands_) {
            if (handler == nullptr) {
                continue;
            }
            for (const auto& command : handler->descriptors()) {
                control_commands_[command_index++] = command;
            }
        }
        for (const auto& command : pool_control_commands_->descriptors()) {
            control_commands_[command_index++] = command;
        }
        for (const auto& command : dhcp_server_control_commands_->descriptors()) {
            control_commands_[command_index++] = command;
        }
    }

    system_status_service_.set_reboot_state(&reboot_pending_, &reboot_due_ms_);
    system_status_service_.set_config_backend(config_runtime_.config_backend());
    system_status_service_.set_task_health_monitor(&task_health_monitor_);
    system_status_service_.set_schema_identity(
        static_cast<uint64_t>(PRF_CONTROL_SCHEMA_ID),
        bootstrap_mode_ ? 0u : 1u
    );
    control_exchange_service_.set_system_status_source(&system_status_service_);
    control_exchange_service_.set_reboot_controller(&system_status_service_);
    control_exchange_service_.set_nonce_source(&nonce_source_);
    control_exchange_service_.set_bootstrap_service(&bootstrap_state_);
    control_exchange_service_.set_commands(std::span<const prf::control::CommandDescriptor>(
        control_commands_.data(),
        command_index
    ));
    return true;
}

bool AppRuntime::prepare_crypto() {
    crypto_keyring_ = std::make_unique<prf::crypto::KeyringStore>(config_runtime_.config_backend());
    crypto_device_keys_ready_ = false;
    bool crypto_key_service_enabled = false;
    bootstrap_mode_ = false;

    if (config_runtime_.device_key_store() == nullptr) {
        PRF_LOG_WARNING("crypto: key service disabled (device key store unavailable)");
        crypto_keyring_.reset();
        crypto_key_service_.reset();
        crypto_control_commands_.set_key_service(nullptr);
        control_exchange_service_.set_key_service(nullptr);
        control_exchange_service_.set_response_signing_policy(prf::control::ResponseSigningPolicy::Never);
    } else {
        crypto_key_service_ =
            std::make_unique<prf::crypto::KeyService>(*config_runtime_.device_key_store(), *crypto_keyring_);
        bootstrap_mode_ = !crypto_key_service_->has_admin_trusted_key();
        if (!bootstrap_state_.prepare(bootstrap_mode_)) {
            PRF_LOG_ERROR("crypto: bootstrap state prepare failed");
            return false;
        }
        if (!nonce_source_.prepare()) {
            PRF_LOG_ERROR("crypto: nonce source prepare failed");
            return false;
        }
        crypto_control_commands_.set_key_service(crypto_key_service_.get());
        control_exchange_service_.set_key_service(crypto_key_service_.get());
        control_exchange_service_.set_nonce_source(&nonce_source_);
        control_exchange_service_.set_bootstrap_service(&bootstrap_state_);
        control_exchange_service_.set_response_signing_policy(prf::control::ResponseSigningPolicy::WhenPossible);
        crypto_key_service_enabled = true;
        system_task_runner_.set_deferred_init_hook(&AppRuntime::deferred_crypto_init, this);
        if (bootstrap_mode_) {
            last_bootstrap_warning_ms_ = 0u;
            maybe_log_bootstrap_reminder(prf::hal::time::now_ms());
        }
    }
    system_status_service_.set_crypto_state(crypto_device_keys_ready_, crypto_key_service_enabled);
    return true;
}

bool AppRuntime::prepare() {
    if (profile::kEnableRadio2) {
        PRF_LOG_ERROR("app: radio2 is enabled but no radio2 runtime exists yet");
        return false;
    }
    // 1) Open config backend and typed sections.
    if (!config_runtime_.prepare()) {
        return false;
    }
    // 2) Bind physical transport backends (USB/W5500).
    if (!prepare_transport_devices()) {
        return false;
    }
    // 3) Connect pool/DHCP/routing/network-provider dependencies.
    if (!prepare_network_services()) {
        return false;
    }
    // 4) Configure crypto, bootstrap mode, and request-auth services.
    if (!prepare_crypto()) {
        return false;
    }
    // 5) Build control interface command contributors.
    if (!prepare_control_interface()) {
        return false;
    }
    // 6) Prepare radio slot 1 HAL and inject it into radio task runner.
    if (!radio1_hal_runtime_.prepare()) {
        return false;
    }

    radio1_task_runner_.set_config_section(config_runtime_.npr1_section());
    radio1_task_runner_.set_radio_hal(radio1_hal_runtime_.hal());
    if (bootstrap_mode_ && task_count_ > 0u && std::string_view(tasks_[task_count_ - 1u].name) == "radio1") {
        --task_count_;
        task_health_monitor_.set_required(prf::system::TaskHealthTaskId::Radio1, false, prf::hal::time::now_ms());
    }

    // 7) Finalize system task bootstrap (GPIO/LED setup).
    // In bootstrap mode on boards with dedicated 4-bit code LEDs (RF Baseboard),
    // the status blink policy must stay disabled so code bits remain stable.
    system_task_runner_.set_status_led_policy_enabled(!(bootstrap_mode_ && profile::kHasBootstrapLeds));
    if (!system_task_runner_.prepare()) {
        PRF_LOG_ERROR("system task runner prepare failed");
        return false;
    }
    maybe_publish_bootstrap_leds();
    return true;
}

std::span<const TaskDescriptor> AppRuntime::tasks() const {
    return std::span<const TaskDescriptor>(tasks_.data(), task_count_);
}

bool AppRuntime::deferred_crypto_init(void* const user_ctx) {
    auto* const self = static_cast<AppRuntime*>(user_ctx);
    if (self == nullptr) {
        return true;
    }
    if (self->crypto_device_keys_ready_) {
        return true;
    }
    prf::crypto::DeviceKeyStore* const store = self->config_runtime_.device_key_store();
    if (store == nullptr) {
        self->system_status_service_.set_crypto_state(false, false);
        return false;
    }
    if (store->ensure_initialized()) {
        self->crypto_device_keys_ready_ = true;
        self->system_status_service_.set_crypto_state(true, self->crypto_key_service_ != nullptr);
        PRF_LOG_INFO("crypto: device key store ready");
        return true;
    }
    self->system_status_service_.set_crypto_state(false, self->crypto_key_service_ != nullptr);
    PRF_LOG_ERROR("crypto: deferred device key init failed");
    return false;
}

void AppRuntime::system_periodic_hook(void* const user_ctx, const uint64_t now_ms) {
    auto* const self = static_cast<AppRuntime*>(user_ctx);
    if (self == nullptr) {
        return;
    }
    self->maybe_log_bootstrap_reminder(now_ms);
}

void AppRuntime::maybe_log_bootstrap_reminder(const uint64_t now_ms) {
    if (!bootstrap_mode_) {
        return;
    }
    if (last_bootstrap_warning_ms_ != 0u && now_ms >= last_bootstrap_warning_ms_ &&
        (now_ms - last_bootstrap_warning_ms_) < kBootstrapReminderPeriodMs) {
        return;
    }
    uint8_t bootstrap_code = 0u;
    if (!bootstrap_state_.current_bootstrap_code(&bootstrap_code)) {
        PRF_LOG_ERROR("crypto: bootstrap code unavailable");
        return;
    }
    last_bootstrap_warning_ms_ = now_ms;
    PRF_LOG_ERROR(
        "device not provisioned, bootstrap code=%u%u%u%u, install first admin key",
        (bootstrap_code >> 3) & 0x1u,
        (bootstrap_code >> 2) & 0x1u,
        (bootstrap_code >> 1) & 0x1u,
        bootstrap_code & 0x1u
    );
}

void AppRuntime::maybe_publish_bootstrap_leds() {
    if (!bootstrap_mode_ || !profile::kHasBootstrapLeds) {
        return;
    }
    uint8_t bootstrap_code = 0u;
    if (!bootstrap_state_.current_bootstrap_code(&bootstrap_code)) {
        PRF_LOG_ERROR("crypto: bootstrap code unavailable for LED publish");
        return;
    }
    write_bootstrap_leds(bootstrap_code);
}

void AppRuntime::write_bootstrap_leds(const uint8_t bootstrap_code) {
    if (!profile::kHasBootstrapLeds) {
        return;
    }
    for (size_t index = 0; index < bootstrap_led_pins_.size(); ++index) {
        const bool bit_high = ((bootstrap_code >> (bootstrap_led_pins_.size() - 1u - index)) & 0x1u) != 0u;
        if (!bootstrap_led_pins_[index].configure_output(bit_high)) {
            PRF_LOG_ERROR("crypto: bootstrap LED init failed gpio=%lu", static_cast<unsigned long>(bootstrap_led_pins_[index].number()));
            return;
        }
    }
}

}  // namespace app::runtime
