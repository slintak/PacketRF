#pragma once

#include <array>
#include <span>

#include "coap/coap.hpp"
#include "control/exchange_service.hpp"

namespace prf::coap {

/// Thin CoAP adapter exposing PacketRF control exchange on `POST /mgmt`.
///
/// This class does not own command semantics. It only bridges one CoAP endpoint
/// to the transport-neutral `prf::control::ExchangeService`.
class ControlInterfaceService final {
public:
    /// Builds one static endpoint table backed by the shared control exchange.
    explicit ControlInterfaceService(prf::control::ExchangeService& exchange);

    /// Returns static CoAP endpoint descriptors owned by this adapter.
    std::span<const EndpointDescriptor> endpoints() const {
        return std::span<const EndpointDescriptor>(endpoints_.data(), endpoints_.size());
    }

private:
    struct HandlerContext final {
        ControlInterfaceService* service = nullptr;
    };

    static bool handle_request(const prf::coap::Request& request, prf::coap::Response* out_response, void* user_ctx);
    bool dispatch_request(const prf::coap::Request& request, prf::coap::Response* out_response);

    prf::control::ExchangeService& exchange_;
    HandlerContext handler_context_{};
    std::array<EndpointDescriptor, 1> endpoints_{};
};

}  // namespace prf::coap
