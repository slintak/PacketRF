#pragma once

#include <cstddef>
#include <span>

#include "control/request.hpp"

namespace prf::control::protocol {

/// Decodes one PacketRF management request payload.
///
/// The management profile is intentionally stricter than generic CBOR helpers:
/// duplicate string keys are rejected so request routing and argument handling
/// cannot degrade into ambiguous last-write-wins behavior.
bool decode_request_payload(
    std::span<const uint8_t> payload,
    std::span<prf::control::RequestArgView> arg_storage,
    std::string_view* out_path,
    size_t* out_arg_count
);

}  // namespace prf::control::protocol
