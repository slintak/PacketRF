#pragma once

#include <cstdint>

#include "net/services/coap_service.hpp"
#include "system/task_health.hpp"

namespace prf::net {

/// Generic task runner that keeps CoAP UDP service active.
///
/// This runner contains transport-level task policy only. It waits for lwIP
/// readiness, starts UDP CoAP service, and retries on failure. Endpoint routing
/// and payload handling are provided separately by `prf::coap::Server` and
/// higher-level control services.
class CoapServiceTaskRunner final {
public:
    /// Constructs CoAP service task runner.
    /// @param coap_service UDP CoAP transport service implementation.
    /// @param port UDP listening port.
    CoapServiceTaskRunner(
        CoapService& coap_service,
        uint16_t port,
        prf::system::ITaskHeartbeatSink* task_heartbeat_sink = nullptr,
        prf::system::TaskHealthTaskId task_id = prf::system::TaskHealthTaskId::Coap
    );

    /// Runs CoAP service task loop forever.
    ///
    /// The loop blocks until lwIP runtime is ready, then repeatedly ensures that
    /// CoAP service is running. On start failure it applies bounded retry delay.
    /// This method never returns.
    [[noreturn]] void run();

private:
    CoapService& coap_service_;
    uint16_t port_;
    prf::system::ITaskHeartbeatSink* task_heartbeat_sink_ = nullptr;
    prf::system::TaskHealthTaskId task_id_ = prf::system::TaskHealthTaskId::Coap;
};

}  // namespace prf::net
