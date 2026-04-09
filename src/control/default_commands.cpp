#include "control/default_commands.hpp"

#include <array>

#include "control/registry.hpp"
#include "control/schema.hpp"

namespace prf::control {

namespace {

struct DefaultCommandSpec final {
    const char* path;
    MatchMode match_mode;
    AuthPolicy auth_policy;
    HandlerFn handler;
};

template <typename Service>
Service* require_service(ResponseWriter* const out_response, Service* const service) {
    if (out_response == nullptr || service == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(ErrorCode::ServiceUnavailable);
        }
        return nullptr;
    }
    return service;
}

template <typename Service>
const Service* require_service(ResponseWriter* const out_response, const Service* const service) {
    if (out_response == nullptr || service == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(ErrorCode::ServiceUnavailable);
        }
        return nullptr;
    }
    return service;
}

bool begin_data_values(
    ResponseWriter* const out_response,
    const std::string_view path,
    const size_t values_pair_count
) {
    return out_response != nullptr &&
        out_response->wire_begin_ok_response(protocol::wire::Kind::Data, path, 1u) &&
        out_response->wire_add_key_u64(static_cast<uint64_t>(protocol::wire::ResponseKey::Values)) &&
        out_response->wire_begin_map(values_pair_count);
}

void handle_control_schema(const Request&, ResponseWriter* const out_response, const ControlServices& services, void*) {
    const auto* const registry = require_service(out_response, services.command_registry);
    if (registry == nullptr) {
        return;
    }
    if (!prf::control::schema::append_schema_catalog(out_response, "/schema", registry->commands())) {
        out_response->set_error(ErrorCode::ServiceUnavailable);
    }
}

void handle_system_healthcheck(const Request&, ResponseWriter* const out_response, const ControlServices& services, void*) {
    const auto* const clock = require_service(out_response, services.clock);
    if (clock == nullptr) {
        return;
    }
    std::array<uint8_t, 8> device_id{};
    const bool has_device_id = services.device_identity != nullptr && services.device_identity->read_unique_id_8(&device_id);
    if (!begin_data_values(out_response, "/system/healthcheck", has_device_id ? 2u : 1u) ||
        !out_response->wire_add_key_text("timestamp") ||
        !out_response->wire_add_u64(clock->unix_time_seconds())) {
        out_response->set_error(ErrorCode::ServiceUnavailable);
        return;
    }

    if (has_device_id) {
        if (!out_response->wire_add_key_text("device_id") ||
            !out_response->wire_add_bytes(std::span<const uint8_t>(device_id.data(), device_id.size()))) {
            out_response->set_error(ErrorCode::ServiceUnavailable);
            return;
        }
    }
}

void handle_system_nonce(const Request& request, ResponseWriter* const out_response, const ControlServices& services, void*) {
    const auto* const nonce_source = require_service(out_response, services.nonce_source);
    if (nonce_source == nullptr) {
        return;
    }
    if (!request.args.empty()) {
        out_response->set_error(ErrorCode::InvalidRequest);
        return;
    }
    NonceSnapshot snapshot{};
    if (!nonce_source->snapshot(&snapshot)) {
        out_response->set_error(ErrorCode::ServiceUnavailable);
        return;
    }
    if (!begin_data_values(out_response, "/system/nonce", 4u) ||
        !out_response->wire_add_key_text("nonce") ||
        !out_response->wire_add_bytes(std::span<const uint8_t>(snapshot.nonce.data(), snapshot.nonce.size())) ||
        !out_response->wire_add_key_text("valid_for_s") ||
        !out_response->wire_add_u64(snapshot.valid_for_s) ||
        !out_response->wire_add_key_text("rotation_period_s") ||
        !out_response->wire_add_u64(snapshot.rotation_period_s) ||
        !out_response->wire_add_key_text("boot_id") ||
        !out_response->wire_add_bytes(std::span<const uint8_t>(snapshot.boot_id.data(), snapshot.boot_id.size()))) {
        out_response->set_error(ErrorCode::ServiceUnavailable);
    }
}

void handle_system_view(
    const Request& request,
    ResponseWriter* const out_response,
    const ControlServices& services,
    void*,
    const SystemView view
) {
    const auto* const status_source = require_service(out_response, services.system_status_source);
    if (status_source == nullptr) {
        return;
    }
    if (!request.args.empty()) {
        out_response->set_error(ErrorCode::InvalidRequest);
        return;
    }
    const char* const path = view == SystemView::Status ? "/system/status" :
                             view == SystemView::Tasks  ? "/system/tasks" :
                                                           "/system/mem";
    if (!begin_data_values(out_response, path, status_source->system_view_field_count(view))) {
        out_response->set_error(ErrorCode::ServiceUnavailable);
        return;
    }
    if (!status_source->append_system_view(view, out_response)) {
        out_response->set_error(ErrorCode::ServiceUnavailable);
    }
}

void handle_system_status(const Request& request, ResponseWriter* const out_response, const ControlServices& services, void*) {
    handle_system_view(request, out_response, services, nullptr, SystemView::Status);
}

void handle_system_tasks(const Request& request, ResponseWriter* const out_response, const ControlServices& services, void*) {
    handle_system_view(request, out_response, services, nullptr, SystemView::Tasks);
}

void handle_system_mem(const Request& request, ResponseWriter* const out_response, const ControlServices& services, void*) {
    handle_system_view(request, out_response, services, nullptr, SystemView::Memory);
}

void handle_system_reboot(const Request& request, ResponseWriter* const out_response, const ControlServices& services, void*) {
    auto* const reboot_controller = require_service(out_response, services.reboot_controller);
    if (reboot_controller == nullptr) {
        return;
    }
    if (!request.args.empty()) {
        out_response->set_error(ErrorCode::InvalidRequest);
        return;
    }
    if (!reboot_controller->request_reboot()) {
        out_response->set_error(ErrorCode::ServiceUnavailable);
        return;
    }
    if (!begin_data_values(out_response, "/system/reboot", 1u) ||
        !out_response->wire_add_key_text("reboot_scheduled") ||
        !out_response->wire_add_bool(true)) {
        out_response->set_error(ErrorCode::ServiceUnavailable);
    }
}

constexpr std::array<DefaultCommandSpec, kDefaultCommandCount> kDefaultCommandSpecs{{
    DefaultCommandSpec{"/schema", MatchMode::Exact, AuthPolicy::PublicRead, &handle_control_schema},
    DefaultCommandSpec{"/system/healthcheck", MatchMode::Exact, AuthPolicy::PublicRead, &handle_system_healthcheck},
    DefaultCommandSpec{"/system/nonce", MatchMode::Exact, AuthPolicy::PublicRead, &handle_system_nonce},
    DefaultCommandSpec{"/system/status", MatchMode::Exact, AuthPolicy::PublicRead, &handle_system_status},
    DefaultCommandSpec{"/system/tasks", MatchMode::Exact, AuthPolicy::PublicRead, &handle_system_tasks},
    DefaultCommandSpec{"/system/mem", MatchMode::Exact, AuthPolicy::PublicRead, &handle_system_mem},
    DefaultCommandSpec{"/system/reboot", MatchMode::Exact, AuthPolicy::AdminOnly, &handle_system_reboot},
}};

}  // namespace

std::array<CommandDescriptor, kDefaultCommandCount> make_default_commands() {
    std::array<CommandDescriptor, kDefaultCommandCount> commands{};
    for (size_t i = 0; i < kDefaultCommandSpecs.size(); ++i) {
        const auto& spec = kDefaultCommandSpecs[i];
        commands[i] = CommandDescriptor{
            spec.path,
            spec.match_mode,
            spec.auth_policy,
            spec.handler,
            nullptr,
        };
    }
    return commands;
}

}  // namespace prf::control
