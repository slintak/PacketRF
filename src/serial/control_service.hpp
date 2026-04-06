#pragma once

#include <array>
#include <cstdint>

#include "control/exchange_service.hpp"
#include "control/limits.hpp"
#include "serial/control_protocol.hpp"
#include "serial/stream_io.hpp"

namespace prf::serial {

/// Serial transport adapter around the transport-neutral control exchange.
///
/// `ControlService` owns the serial framing loop, maps framing failures to
/// serial transport status codes, and forwards decoded control payloads into
/// `prf::control::ExchangeService`.
class ControlService final {
public:
    /// Creates service over a caller-owned exchange orchestrator and stream backend.
    ControlService(
        prf::control::ExchangeService& exchange,
        IStreamIo& io,
        uint64_t rx_timeout_ms = 250u,
        uint32_t tx_timeout_ms = 100u
    );

    /// Initializes the underlying stream backend.
    bool start();
    /// Returns whether `start()` succeeded and service can process traffic.
    bool is_running() const;
    /// Services RX/TX work for the serial control transport.
    void service();

private:
    void handle_decode_result(const ControlFrameViewDecodeResult& result);
    void send_transport_error(uint8_t sequence, ControlTransportStatus status);
    void send_exchange_response(uint8_t sequence, prf::control::ExchangeResponse* exchange_response);

    prf::control::ExchangeService& exchange_;
    IStreamIo& io_;
    ControlFrameStreamDecoder decoder_;
    uint32_t tx_timeout_ms_ = 0u;
    bool running_ = false;
    std::array<uint8_t, 64> rx_buffer_{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> exchange_rx_scratch_{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> exchange_tx_buffer_{};
    std::array<uint8_t, kDefaultMaxEncodedControlFrameBytes> frame_tx_buffer_{};
};

}  // namespace prf::serial
