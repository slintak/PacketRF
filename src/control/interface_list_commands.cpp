#include "control/interface_list_commands.hpp"

#include "control/errors.hpp"
#include "control/limits.hpp"
#include "control/response_writer.hpp"
#include "control/schema.hpp"

namespace prf::control {

InterfaceListCommands::InterfaceListCommands(const std::span<const char* const> iface_names)
    : iface_names_(iface_names),
      descriptors_{{
          CommandDescriptor{"/interface/list", MatchMode::Exact, AuthPolicy::PublicRead, &InterfaceListCommands::handle_list, this},
          CommandDescriptor{"/interface/schema", MatchMode::Exact, AuthPolicy::PublicRead, &InterfaceListCommands::handle_schema, this},
      }} {}

void InterfaceListCommands::handle_list(const Request& request, ResponseWriter* const out_response, const ControlServices&, void* const user_ctx) {
    if (out_response == nullptr || user_ctx == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(ErrorCode::ServiceUnavailable);
        }
        return;
    }
    if (!request.args.empty()) {
        out_response->set_error(ErrorCode::InvalidRequest);
        return;
    }

    const auto& self = *static_cast<const InterfaceListCommands*>(user_ctx);
    size_t item_count = 0u;
    for (const char* const name : self.iface_names_) {
        if (name != nullptr) {
            ++item_count;
        }
    }
    if (item_count > kControlMaxListItemCount) {
        out_response->set_error(ErrorCode::ServiceUnavailable);
        return;
    }

    if (!out_response->wire_begin_ok_response(protocol::wire::Kind::List, "/interface/list", 1u) ||
        !out_response->wire_add_key_u64(static_cast<uint64_t>(protocol::wire::ResponseKey::Items)) ||
        !out_response->wire_begin_array(item_count)) {
        out_response->set_error(ErrorCode::ServiceUnavailable);
        return;
    }
    for (const char* const name : self.iface_names_) {
        if (name == nullptr) {
            continue;
        }
        if (!out_response->wire_begin_map(1u) ||
            !out_response->wire_add_key_text("id") ||
            !out_response->wire_add_text(name)) {
            out_response->set_error(ErrorCode::ServiceUnavailable);
            return;
        }
    }
}

void InterfaceListCommands::handle_schema(const Request& request, ResponseWriter* const out_response, const ControlServices&, void* const user_ctx) {
    if (out_response == nullptr || user_ctx == nullptr) {
        if (out_response != nullptr) {
            out_response->set_error(ErrorCode::ServiceUnavailable);
        }
        return;
    }
    if (!request.args.empty()) {
        out_response->set_error(ErrorCode::InvalidRequest);
        return;
    }
    constexpr std::array<prf::control::schema::DescriptorView, 2> kSchemaDescriptors{{
        {"/interface/list", AuthPolicy::PublicRead, MatchMode::Exact},
        {"/interface/<iface>/schema", AuthPolicy::PublicRead, MatchMode::Exact},
    }};
    if (!prf::control::schema::append_schema_catalog(
            out_response,
            "/interface/schema",
            std::span<const prf::control::schema::DescriptorView>(kSchemaDescriptors.data(), kSchemaDescriptors.size()),
            "/interface/"
        )) {
        out_response->set_error(ErrorCode::ServiceUnavailable);
    }
}

}  // namespace prf::control
