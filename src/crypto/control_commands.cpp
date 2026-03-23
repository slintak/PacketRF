#include "crypto/control_commands.hpp"

#include <array>
#include <cstddef>
#include <string_view>

#include "control/errors.hpp"
#include "control/limits.hpp"
#include "control/request_args.hpp"
#include "control/response_writer.hpp"
#include "control/schema.hpp"
#include "crypto/ed25519.hpp"

namespace prf::crypto {

namespace {

constexpr std::string_view kFieldPublicKey = "public_key";
constexpr std::string_view kFieldKeyId = "key_id";
constexpr std::string_view kFieldTrusted = "trusted";
constexpr std::string_view kFieldAdmin = "admin";
constexpr std::string_view kFieldNprPeer = "npr_peer";
constexpr std::string_view kOwnedState = "owned";
constexpr std::string_view kBootstrapRequiredState = "bootstrap-required";

struct ParsedKeyFlags final {
    prf::crypto::KeyFlags mask = prf::crypto::KeyFlags::NONE;
    prf::crypto::KeyFlags values = prf::crypto::KeyFlags::NONE;
};

CryptoControlCommands* self_from(void* const user_ctx) {
    return static_cast<CryptoControlCommands*>(user_ctx);
}

prf::crypto::KeyFlags append_flag_if(
    const bool present,
    const bool enabled,
    const prf::crypto::KeyFlags flag,
    prf::crypto::KeyFlags* const io_mask
) {
    if (!present || io_mask == nullptr) {
        return prf::crypto::KeyFlags::NONE;
    }
    *io_mask |= flag;
    return enabled ? flag : prf::crypto::KeyFlags::NONE;
}

bool begin_data_values(
    prf::control::ResponseWriter* const out_response,
    const std::string_view path,
    const size_t values_pair_count
) {
    return out_response != nullptr &&
        out_response->wire_begin_ok_response(prf::control::protocol::wire::Kind::Data, path, 1u) &&
        out_response->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Values)) &&
        out_response->wire_begin_map(values_pair_count);
}

void add_key_id_field(prf::control::ResponseWriter* const out_response, std::span<const uint8_t> key_id) {
    if (out_response == nullptr) {
        return;
    }
    if (!out_response->wire_add_key_text("key_id") || !out_response->wire_add_bytes(key_id)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
    }
}

bool read_key_id(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    prf::crypto::KeyId* const out_key_id
) {
    if (out_key_id != nullptr && read_fixed_bytes_arg(request, kFieldKeyId, out_key_id)) {
        return true;
    }
    if (out_response != nullptr) {
        out_response->set_error(prf::control::ErrorCode::InvalidRequest);
    }
    return false;
}

bool read_optional_key_flags(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    ParsedKeyFlags* const out_flags
) {
    if (out_flags == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        }
        return false;
    }

    bool trusted = false;
    bool trusted_present = false;
    bool admin = false;
    bool admin_present = false;
    bool npr_peer = false;
    bool npr_peer_present = false;
    if (!read_bool_optional(request, kFieldTrusted, &trusted, &trusted_present) ||
        !read_bool_optional(request, kFieldAdmin, &admin, &admin_present) ||
        !read_bool_optional(request, kFieldNprPeer, &npr_peer, &npr_peer_present)) {
        if (out_response != nullptr) {
            out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        }
        return false;
    }

    out_flags->mask = prf::crypto::KeyFlags::NONE;
    out_flags->values = prf::crypto::KeyFlags::NONE;
    out_flags->values |= append_flag_if(trusted_present, trusted, prf::crypto::KeyFlags::TRUSTED, &out_flags->mask);
    out_flags->values |= append_flag_if(admin_present, admin, prf::crypto::KeyFlags::ADMIN, &out_flags->mask);
    out_flags->values |= append_flag_if(npr_peer_present, npr_peer, prf::crypto::KeyFlags::NPR_PEER, &out_flags->mask);
    return true;
}

struct KeysListStreamContext final {
    prf::control::ResponseWriter* out_response = nullptr;
};

struct KeysListCountContext final {
    size_t count = 0u;
};

bool count_trusted_key_record_visitor(const prf::crypto::TrustedKeyRecord&, void* const user_ctx) {
    auto* const ctx = static_cast<KeysListCountContext*>(user_ctx);
    if (ctx == nullptr) {
        return false;
    }
    if (ctx->count >= prf::control::kControlMaxListItemCount) {
        return false;
    }
    ++ctx->count;
    return true;
}

bool append_trusted_key_record_list_item_visitor(const prf::crypto::TrustedKeyRecord& record, void* const user_ctx) {
    auto* const ctx = static_cast<KeysListStreamContext*>(user_ctx);
    if (ctx == nullptr || ctx->out_response == nullptr) {
        return false;
    }
    auto* const out = ctx->out_response;
    return out->wire_begin_map(5u) &&
           out->wire_add_key_text("key_id") &&
           out->wire_add_bytes(std::span<const uint8_t>(record.key_id.data(), record.key_id.size())) &&
           out->wire_add_key_text("public_key") &&
           out->wire_add_bytes(std::span<const uint8_t>(record.public_key.data(), record.public_key.size())) &&
           out->wire_add_key_text("trusted") &&
           out->wire_add_bool(prf::crypto::has_flag(record.flags, prf::crypto::KeyFlags::TRUSTED)) &&
           out->wire_add_key_text("admin") &&
           out->wire_add_bool(prf::crypto::has_flag(record.flags, prf::crypto::KeyFlags::ADMIN)) &&
           out->wire_add_key_text("npr_peer") &&
           out->wire_add_bool(prf::crypto::has_flag(record.flags, prf::crypto::KeyFlags::NPR_PEER));
}

IKeyService* require_key_service(prf::control::ResponseWriter* const out_response, void* const user_ctx) {
    auto* const self = self_from(user_ctx);
    if (self == nullptr || self->key_service() == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return nullptr;
    }
    return self->key_service();
}

const IBootstrapService* require_bootstrap_service(prf::control::ResponseWriter* const out_response, void* const user_ctx) {
    auto* const self = self_from(user_ctx);
    if (self == nullptr || self->bootstrap_service() == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return nullptr;
    }
    return self->bootstrap_service();
}

bool should_publish_descriptor(
    const CryptoControlCommands& self,
    const prf::control::CommandDescriptor& descriptor
) {
    const std::string_view path = descriptor.path != nullptr ? std::string_view(descriptor.path) : std::string_view{};
    const bool bootstrap_required = self.bootstrap_service() != nullptr && self.bootstrap_service()->bootstrap_required();
    if (bootstrap_required) {
        return path == "/crypto/schema" || path == "/crypto/device" || path == "/crypto/bootstrap/status" ||
               path == "/crypto/bootstrap/install";
    }
    return !path.starts_with("/crypto/bootstrap/");
}

void handle_keys_add(const prf::control::Request& request, prf::control::ResponseWriter* const out_response, IKeyService& key_service) {
    prf::crypto::Ed25519PublicKey public_key{};
    if (!read_fixed_bytes_arg(request, kFieldPublicKey, &public_key)) {
        out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        return;
    }

    ParsedKeyFlags flags{};
    if (!read_optional_key_flags(request, out_response, &flags)) {
        return;
    }

    prf::crypto::KeyId key_id{};
    if (!key_service.add_trusted_key(public_key, flags.values, &key_id)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    if (!begin_data_values(out_response, "/crypto/keys/add", 1u)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    add_key_id_field(out_response, key_id);
}

void handle_keys_remove(const prf::control::Request& request, prf::control::ResponseWriter* const out_response, IKeyService& key_service) {
    prf::crypto::KeyId key_id{};
    if (!read_key_id(request, out_response, &key_id)) {
        return;
    }
    if (!key_service.remove_trusted_key(key_id)) {
        out_response->set_error(prf::control::ErrorCode::NotFound);
        return;
    }
    if (!begin_data_values(out_response, "/crypto/keys/remove", 2u)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    add_key_id_field(out_response, key_id);
    if (out_response->ok() &&
        (!out_response->wire_add_key_text("removed") || !out_response->wire_add_bool(true))) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
    }
}

void handle_keys_set_flags(const prf::control::Request& request, prf::control::ResponseWriter* const out_response, IKeyService& key_service) {
    prf::crypto::KeyId key_id{};
    if (!read_key_id(request, out_response, &key_id)) {
        return;
    }

    ParsedKeyFlags flags{};
    if (!read_optional_key_flags(request, out_response, &flags)) {
        return;
    }
    if (flags.mask == prf::crypto::KeyFlags::NONE) {
        out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        return;
    }

    if (!key_service.update_trusted_key_flags(key_id, flags.mask, flags.values)) {
        out_response->set_error(prf::control::ErrorCode::NotFound);
        return;
    }
    if (!begin_data_values(out_response, "/crypto/keys/set-flags", 1u)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    add_key_id_field(out_response, key_id);
}

constexpr std::array<CryptoControlCommands::KeysDispatchTarget, 3> kKeysDispatchTargets{{
    CryptoControlCommands::KeysDispatchTarget{"/crypto/keys/add", &handle_keys_add},
    CryptoControlCommands::KeysDispatchTarget{"/crypto/keys/remove", &handle_keys_remove},
    CryptoControlCommands::KeysDispatchTarget{"/crypto/keys/set-flags", &handle_keys_set_flags},
}};

}  // namespace

CryptoControlCommands::CryptoControlCommands(IKeyService* const key_service, const IBootstrapService* const bootstrap_service)
    : key_service_(key_service),
      bootstrap_service_(bootstrap_service),
      descriptors_{{
          prf::control::CommandDescriptor{"/crypto/schema", prf::control::MatchMode::Exact, prf::control::AuthPolicy::PublicRead, &CryptoControlCommands::handle_schema, this},
          prf::control::CommandDescriptor{"/crypto/device", prf::control::MatchMode::Exact, prf::control::AuthPolicy::PublicRead, &CryptoControlCommands::handle_device, this},
          prf::control::CommandDescriptor{"/crypto/bootstrap/status", prf::control::MatchMode::Exact, prf::control::AuthPolicy::PublicRead, &CryptoControlCommands::handle_bootstrap_status, this},
          prf::control::CommandDescriptor{"/crypto/bootstrap/install", prf::control::MatchMode::Exact, prf::control::AuthPolicy::Signed, &CryptoControlCommands::handle_bootstrap_install, this},
          prf::control::CommandDescriptor{"/crypto/keys/list", prf::control::MatchMode::Exact, prf::control::AuthPolicy::PublicRead, &CryptoControlCommands::handle_keys_list, this},
          prf::control::CommandDescriptor{"/crypto/keys/", prf::control::MatchMode::Prefix, prf::control::AuthPolicy::AdminOnly, &CryptoControlCommands::handle_keys_dispatch, this},
      }} {}

void CryptoControlCommands::handle_schema(
    const prf::control::Request&,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices&,
    void* const user_ctx
) {
    auto* const self = self_from(user_ctx);
    if (self == nullptr || out_response == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        }
        return;
    }
    std::array<prf::control::CommandDescriptor, 6> visible{};
    size_t visible_count = 0u;
    for (const auto& descriptor : self->descriptors()) {
        if (should_publish_descriptor(*self, descriptor)) {
            visible[visible_count++] = descriptor;
        }
    }
    if (!prf::control::schema::append_schema_catalog(
            out_response,
            "/crypto/schema",
            std::span<const prf::control::CommandDescriptor>(visible.data(), visible_count),
            "/crypto/"
        )) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
    }
}

void CryptoControlCommands::handle_device(
    const prf::control::Request&,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices&,
    void* const user_ctx
) {
    IKeyService* const key_service = require_key_service(out_response, user_ctx);
    if (key_service == nullptr) {
        return;
    }
    prf::crypto::Ed25519PublicKey public_key{};
    prf::crypto::KeyId key_id{};
    if (!key_service->device_identity(&public_key, &key_id)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    if (!begin_data_values(out_response, "/crypto/device", 2u) ||
        !out_response->wire_add_key_text("public_key") ||
        !out_response->wire_add_bytes(public_key)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    add_key_id_field(out_response, key_id);
}

void CryptoControlCommands::handle_bootstrap_status(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices& services,
    void* const user_ctx
) {
    if (!request.args.empty()) {
        out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        return;
    }
    IKeyService* const key_service = require_key_service(out_response, user_ctx);
    const IBootstrapService* const bootstrap_service = require_bootstrap_service(out_response, user_ctx);
    if (key_service == nullptr || bootstrap_service == nullptr) {
        return;
    }
    const bool bootstrap_required = bootstrap_service->bootstrap_required();
    prf::crypto::Ed25519PublicKey public_key{};
    prf::crypto::KeyId key_id{};
    if (!key_service->device_identity(&public_key, &key_id)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    std::array<uint8_t, 8> device_id{};
    const bool has_device_id =
        services.device_identity != nullptr && services.device_identity->read_unique_id_8(&device_id);
    prf::control::NonceSnapshot snapshot{};
    const bool has_boot_id = services.nonce_source != nullptr && services.nonce_source->snapshot(&snapshot);
    const size_t values_count = 4u + (has_device_id ? 1u : 0u) + (has_boot_id ? 1u : 0u);
    if (!begin_data_values(out_response, "/crypto/bootstrap/status", values_count) ||
        !out_response->wire_add_key_text("ownership_state") ||
        !out_response->wire_add_text(bootstrap_required ? kBootstrapRequiredState : kOwnedState) ||
        !out_response->wire_add_key_text("bootstrap_required") ||
        !out_response->wire_add_bool(bootstrap_required) ||
        !out_response->wire_add_key_text("bootstrap_code_required") ||
        !out_response->wire_add_bool(bootstrap_required) ||
        !out_response->wire_add_key_text("device_key_id") ||
        !out_response->wire_add_bytes(key_id)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }

    if (has_device_id &&
        (!out_response->wire_add_key_text("device_id") ||
         !out_response->wire_add_bytes(std::span<const uint8_t>(device_id.data(), device_id.size())))) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    if (has_boot_id &&
        (!out_response->wire_add_key_text("boot_id") ||
         !out_response->wire_add_bytes(std::span<const uint8_t>(snapshot.boot_id.data(), snapshot.boot_id.size())))) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
}

void CryptoControlCommands::handle_bootstrap_install(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices& services,
    void* const user_ctx
) {
    IKeyService* const key_service = require_key_service(out_response, user_ctx);
    const IBootstrapService* const bootstrap_service = require_bootstrap_service(out_response, user_ctx);
    if (key_service == nullptr || bootstrap_service == nullptr) {
        return;
    }
    if (!bootstrap_service->bootstrap_required()) {
        out_response->set_error(prf::control::ErrorCode::BootstrapAlreadyCompleted);
        return;
    }
    if (!request.bootstrap_verified) {
        out_response->set_error(prf::control::ErrorCode::InvalidBootstrapRequest);
        return;
    }
    if (!request.args.empty()) {
        out_response->set_error(prf::control::ErrorCode::InvalidRequest);
        return;
    }
    if (request.signer_key_id.size() != prf::crypto::kKeyIdSize) {
        out_response->set_error(prf::control::ErrorCode::InvalidBootstrapRequest);
        return;
    }
    prf::crypto::Ed25519PublicKey public_key{};
    if (request.bootstrap_key.size() != public_key.size()) {
        out_response->set_error(prf::control::ErrorCode::InvalidBootstrapRequest);
        return;
    }
    for (size_t i = 0; i < public_key.size(); ++i) {
        public_key[i] = request.bootstrap_key[i];
    }
    prf::crypto::KeyId key_id{};
    if (!key_service->add_trusted_key(public_key, prf::crypto::KeyFlags::TRUSTED | prf::crypto::KeyFlags::ADMIN, &key_id)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    if (services.reboot_controller == nullptr || !services.reboot_controller->request_reboot()) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }
    if (!begin_data_values(out_response, "/crypto/bootstrap/install", 3u) ||
        !out_response->wire_add_key_text("ownership_state") ||
        !out_response->wire_add_text(kOwnedState) ||
        !out_response->wire_add_key_text("reboot_scheduled") ||
        !out_response->wire_add_bool(true) ||
        !out_response->wire_add_key_text("key_id") ||
        !out_response->wire_add_bytes(key_id)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
    }
}

void CryptoControlCommands::handle_keys_list(
    const prf::control::Request&,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices&,
    void* const user_ctx
) {
    IKeyService* const key_service = require_key_service(out_response, user_ctx);
    if (key_service == nullptr) {
        return;
    }

    KeysListCountContext count_ctx{};
    if (!key_service->for_each_trusted_key(&count_trusted_key_record_visitor, &count_ctx)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }

    if (!out_response->wire_begin_ok_response(prf::control::protocol::wire::Kind::List, "/crypto/keys/list", 1u) ||
        !out_response->wire_add_key_u64(static_cast<uint64_t>(prf::control::protocol::wire::ResponseKey::Items)) ||
        !out_response->wire_begin_array(count_ctx.count)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
        return;
    }

    KeysListStreamContext stream_ctx{
        .out_response = out_response,
    };
    if (!key_service->for_each_trusted_key(&append_trusted_key_record_list_item_visitor, &stream_ctx)) {
        out_response->set_error(prf::control::ErrorCode::ServiceUnavailable);
    }
}

void CryptoControlCommands::handle_keys_dispatch(
    const prf::control::Request& request,
    prf::control::ResponseWriter* const out_response,
    const prf::control::ControlServices&,
    void* const user_ctx
) {
    IKeyService* const key_service = require_key_service(out_response, user_ctx);
    if (key_service == nullptr) {
        return;
    }

    const auto* const target = find_keys_dispatch_target(request.path);
    if (target != nullptr) {
        target->handler(request, out_response, *key_service);
        return;
    }
    out_response->set_error(prf::control::ErrorCode::NotFound);
}

const CryptoControlCommands::KeysDispatchTarget* CryptoControlCommands::find_keys_dispatch_target(const std::string_view path) {
    for (const auto& target : kKeysDispatchTargets) {
        if (target.path == path) {
            return &target;
        }
    }
    return nullptr;
}

}  // namespace prf::crypto
