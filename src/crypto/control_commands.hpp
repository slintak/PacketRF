#pragma once

#include <array>
#include <span>
#include <string_view>

#include "control/command_descriptor.hpp"
#include "crypto/key_service.hpp"

namespace prf::crypto {

/// Bootstrap-mode state published to crypto control commands.
class IBootstrapService {
public:
    virtual ~IBootstrapService() = default;
    /// Returns true when device is still waiting for first admin key bootstrap.
    virtual bool bootstrap_required() const = 0;
    /// Returns current bootstrap code shown to operator.
    virtual bool current_bootstrap_code(uint8_t* out_code) const = 0;
};

/// Control adapter for device identity and trusted-key management.
class CryptoControlCommands final {
public:
    struct KeysDispatchTarget final {
        std::string_view path;
        void (*handler)(const prf::control::Request& request, prf::control::ResponseWriter* out_response, IKeyService& key_service);
    };

    explicit CryptoControlCommands(IKeyService* key_service = nullptr, const IBootstrapService* bootstrap_service = nullptr);

    void set_key_service(IKeyService* key_service) { key_service_ = key_service; }
    IKeyService* key_service() const { return key_service_; }
    void set_bootstrap_service(const IBootstrapService* bootstrap_service) { bootstrap_service_ = bootstrap_service; }
    const IBootstrapService* bootstrap_service() const { return bootstrap_service_; }

    std::span<const prf::control::CommandDescriptor> descriptors() const {
        return std::span<const prf::control::CommandDescriptor>(descriptors_.data(), descriptors_.size());
    }

private:
    static void handle_device(const prf::control::Request& request, prf::control::ResponseWriter* out_response, const prf::control::ControlServices& services, void* user_ctx);
    static void handle_schema(const prf::control::Request& request, prf::control::ResponseWriter* out_response, const prf::control::ControlServices& services, void* user_ctx);
    static void handle_bootstrap_status(const prf::control::Request& request, prf::control::ResponseWriter* out_response, const prf::control::ControlServices& services, void* user_ctx);
    static void handle_bootstrap_install(const prf::control::Request& request, prf::control::ResponseWriter* out_response, const prf::control::ControlServices& services, void* user_ctx);
    static void handle_keys_list(const prf::control::Request& request, prf::control::ResponseWriter* out_response, const prf::control::ControlServices& services, void* user_ctx);
    static void handle_keys_dispatch(const prf::control::Request& request, prf::control::ResponseWriter* out_response, const prf::control::ControlServices& services, void* user_ctx);
    static const KeysDispatchTarget* find_keys_dispatch_target(std::string_view path);

    IKeyService* key_service_ = nullptr;
    const IBootstrapService* bootstrap_service_ = nullptr;
    std::array<prf::control::CommandDescriptor, 6> descriptors_{};
};

}  // namespace prf::crypto
