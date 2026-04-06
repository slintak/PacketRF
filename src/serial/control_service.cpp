#include "serial/control_service.hpp"

#include <utility>

#include "control/errors.hpp"
#include "hal/time.hpp"
#include "logger/logger.hpp"

namespace prf::serial {
namespace {

ControlResponseCode response_code_for_error(const prf::control::ErrorCode error_code) {
    switch (error_code) {
        case prf::control::ErrorCode::InvalidRequest:
            return ControlResponseCode::InvalidRequest;
        case prf::control::ErrorCode::Unauthorized:
            return ControlResponseCode::Unauthorized;
        case prf::control::ErrorCode::NotFound:
            return ControlResponseCode::NotFound;
        case prf::control::ErrorCode::Busy:
            return ControlResponseCode::Busy;
        case prf::control::ErrorCode::ServiceUnavailable:
        default:
            return ControlResponseCode::ServiceUnavailable;
    }
}

ControlResponseCode response_code_for_exchange_response(const prf::control::ExchangeResponse& response) {
    if (response.ok) {
        return response.use_changed_code ? ControlResponseCode::Changed : ControlResponseCode::Ok;
    }
    return response_code_for_error(response.error);
}

bool is_canonical_request_frame(const ControlFrameView& frame) {
    return frame.kind == ControlFrameKind::Request &&
        frame.transport_status == ControlTransportStatus::Ok &&
        frame.response_code == ControlResponseCode::Ok;
}

}  // namespace

ControlService::ControlService(
    prf::control::ExchangeService& exchange,
    IStreamIo& io,
    const uint64_t rx_timeout_ms,
    const uint32_t tx_timeout_ms
)
    : exchange_(exchange),
      io_(io),
      decoder_(rx_timeout_ms),
      tx_timeout_ms_(tx_timeout_ms) {}

bool ControlService::start() {
    if (running_) {
        return true;
    }
    running_ = io_.init();
    if (running_) {
        PRF_LOG_INFO("control serial service: ready on %s", io_.label());
    }
    return running_;
}

bool ControlService::is_running() const {
    return running_;
}

void ControlService::service() {
    if (!running_) {
        return;
    }

    io_.service();

    while (const uint32_t available = io_.available()) {
        const uint32_t to_read = (available > rx_buffer_.size()) ? static_cast<uint32_t>(rx_buffer_.size()) : available;
        const uint32_t received = io_.read(rx_buffer_.data(), to_read);
        if (received == 0u) {
            break;
        }

        for (uint32_t i = 0u; i < received; ++i) {
            ControlFrameViewDecodeResult result{};
            if (decoder_.push_byte_view(rx_buffer_[i], prf::hal::time::now_ms(), &result)) {
                handle_decode_result(result);
            }
        }
    }

    decoder_.discard_stale(prf::hal::time::now_ms());
}

void ControlService::handle_decode_result(const ControlFrameViewDecodeResult& result) {
    if (!result.frame_ready) {
        if (result.reply_ready) {
            send_transport_error(result.reply_sequence, result.status);
        }
        return;
    }

    if (!is_canonical_request_frame(result.frame)) {
        send_transport_error(result.frame.sequence, ControlTransportStatus::InvalidFrame);
        return;
    }

    prf::control::ExchangeResponse exchange_response{};
    if (!exchange_.dispatch(
            prf::control::ExchangeRequest{
                .payload = result.frame.payload,
                .has_content_format = result.frame.has_content_format,
                .content_format = result.frame.content_format,
            },
            prf::control::ExchangeBuffers{
                .rx_scratch = std::span<uint8_t>(exchange_rx_scratch_),
                .tx_buffer = std::span<uint8_t>(exchange_tx_buffer_),
            },
            &exchange_response
        )) {
        send_transport_error(result.frame.sequence, ControlTransportStatus::InternalError);
        return;
    }

    send_exchange_response(result.frame.sequence, &exchange_response);
}

void ControlService::send_transport_error(const uint8_t sequence, const ControlTransportStatus status) {
    std::span<const uint8_t> encoded{};
    if (!encode_control_frame_into(
            ControlFrameView{
                .kind = ControlFrameKind::Response,
                .sequence = sequence,
                .transport_status = status,
                .response_code = ControlResponseCode::Ok,
                .has_content_format = false,
                .content_format = 0u,
                .payload = {},
            },
            std::span<uint8_t>(exchange_rx_scratch_).first(prf::serial::kDefaultMaxRawControlFrameBytes),
            std::span<uint8_t>(frame_tx_buffer_),
            &encoded
        )) {
        return;
    }
    if (io_.write(encoded.data(), static_cast<uint32_t>(encoded.size()), tx_timeout_ms_) != static_cast<uint32_t>(encoded.size())) {
        PRF_LOG_WARNING("control serial service: failed to send transport error on %s", io_.label());
    }
}

void ControlService::send_exchange_response(
    const uint8_t sequence,
    prf::control::ExchangeResponse* const exchange_response
) {
    if (exchange_response == nullptr) {
        return;
    }

    ControlResponseCode response_code = response_code_for_exchange_response(*exchange_response);
    bool has_content_format = exchange_response->has_content_format;
    uint16_t content_format = exchange_response->content_format;
    std::span<const uint8_t> response_payload = exchange_response->payload;

    if (encoded_control_frame_upper_bound(response_payload.size()) > kDefaultMaxEncodedControlFrameBytes) {
        PRF_LOG_WARNING(
            "control serial service: response too large on %s (%u B payload)",
            io_.label(),
            static_cast<unsigned>(response_payload.size())
        );
        response_code = ControlResponseCode::ServiceUnavailable;
        has_content_format = false;
        content_format = 0u;
        response_payload = {};
    }

    std::span<const uint8_t> encoded{};
    if (!encode_control_frame_into(
            ControlFrameView{
                .kind = ControlFrameKind::Response,
                .sequence = sequence,
                .transport_status = ControlTransportStatus::Ok,
                .response_code = response_code,
                .has_content_format = has_content_format,
                .content_format = content_format,
                .payload = response_payload,
            },
            std::span<uint8_t>(exchange_rx_scratch_).first(prf::serial::kDefaultMaxRawControlFrameBytes),
            std::span<uint8_t>(frame_tx_buffer_),
            &encoded
        )) {
        PRF_LOG_WARNING("control serial service: failed to encode response on %s", io_.label());
        return;
    }

    if (io_.write(encoded.data(), static_cast<uint32_t>(encoded.size()), tx_timeout_ms_) != static_cast<uint32_t>(encoded.size())) {
        PRF_LOG_WARNING("control serial service: failed to send response on %s", io_.label());
    }
}

}  // namespace prf::serial
