#include "coap/control_interface_service.hpp"

#include <utility>

#include "control/errors.hpp"
#include "control/limits.hpp"

namespace prf::coap {
namespace {

constexpr uint8_t kCodeChanged = make_code(2u, 4u);
constexpr uint8_t kCodeContent = make_code(2u, 5u);
constexpr uint8_t kCodeBadRequest = make_code(4u, 0u);
constexpr uint8_t kCodeUnauthorized = make_code(4u, 1u);
constexpr uint8_t kCodeNotFound = make_code(4u, 4u);
constexpr uint8_t kCodeServiceUnavailable = make_code(5u, 3u);

uint8_t coap_code_for_error(const prf::control::ErrorCode error_code) {
    switch (error_code) {
        case prf::control::ErrorCode::InvalidRequest:
            return kCodeBadRequest;
        case prf::control::ErrorCode::Unauthorized:
            return kCodeUnauthorized;
        case prf::control::ErrorCode::NotFound:
            return kCodeNotFound;
        case prf::control::ErrorCode::Busy:
        case prf::control::ErrorCode::ServiceUnavailable:
        default:
            return kCodeServiceUnavailable;
    }
}

uint8_t coap_code_for_exchange_response(const prf::control::ExchangeResponse& response) {
    if (response.ok) {
        return response.use_changed_code ? kCodeChanged : kCodeContent;
    }
    return coap_code_for_error(response.error);
}

}  // namespace

ControlInterfaceService::ControlInterfaceService(prf::control::ExchangeService& exchange)
    : exchange_(exchange),
      handler_context_{this},
      endpoints_{{
          EndpointDescriptor{
              Method::Post,
              "/mgmt",
              &ControlInterfaceService::handle_request,
              &handler_context_,
          },
      }} {}

bool ControlInterfaceService::handle_request(
    const prf::coap::Request& request,
    prf::coap::Response* const out_response,
    void* const user_ctx
) {
    const auto* const ctx = static_cast<const HandlerContext*>(user_ctx);
    if (ctx == nullptr || ctx->service == nullptr || out_response == nullptr) {
        return false;
    }
    return ctx->service->dispatch_request(request, out_response);
}

bool ControlInterfaceService::dispatch_request(const prf::coap::Request& request, prf::coap::Response* const out_response) {
    if (out_response == nullptr) {
        return false;
    }
    if (request.scratch.size() < prf::control::kControlMaxWireBytes) {
        return false;
    }
    const std::span<uint8_t> tx_buffer = out_response->writable_payload_buffer();
    if (tx_buffer.size() < prf::control::kControlMaxWireBytes) {
        return false;
    }
    prf::control::ExchangeResponse exchange_response{};
    if (!exchange_.dispatch(
            prf::control::ExchangeRequest{
                .payload = request.payload,
                .has_content_format = request.has_content_format,
                .content_format = request.content_format,
            },
            prf::control::ExchangeBuffers{
                .rx_scratch = request.scratch.first(prf::control::kControlMaxWireBytes),
                .tx_buffer = tx_buffer.first(prf::control::kControlMaxWireBytes),
            },
            &exchange_response
        )) {
        return false;
    }

    out_response->code = coap_code_for_exchange_response(exchange_response);
    out_response->set_payload(exchange_response.payload);
    out_response->has_content_format = exchange_response.has_content_format;
    out_response->content_format = exchange_response.content_format;
    return true;
}

}  // namespace prf::coap
