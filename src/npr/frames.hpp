#pragma once

/// Umbrella include for NPR frame encode/decode helpers.
/// Keep this header lightweight: include when callers need multiple frame types.

#include "npr/frames/frame_decoder.hpp"
#include "npr/frames/ipv4_frame.hpp"
#include "npr/frames/null_frame.hpp"
#include "npr/frames/signaling_frame.hpp"
#include "npr/frames/tdma_allocation_frame.hpp"
