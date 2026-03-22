#pragma once

#include <cstdint>

extern "C" {
#include "lfs.h"
}

namespace prf::config {

/// Classification of a failed LittleFS mount attempt.
///
/// PacketRF keeps the policy intentionally conservative. Only corruption
/// reported directly by LittleFS is currently treated as an explicit
/// "filesystem contents are not trustworthy" signal. Other failures are not
/// auto-formatted because they may indicate transport, flash, partition, or
/// integration issues where destructive recovery would hide the real problem.
enum class LittleFsMountFailureClass : uint8_t {
    RecoverableNoFormat = 0u,
    UnrecoverableFormatEligible,
};

/// Action selected by PacketRF LittleFS mount recovery policy.
enum class LittleFsMountRecoveryAction : uint8_t {
    None = 0u,
    FailWithoutFormat,
    FormatAndRetryMount,
};

/// Result of evaluating one failed mount attempt against PacketRF policy.
struct LittleFsMountRecoveryDecision final {
    LittleFsMountFailureClass failure_class = LittleFsMountFailureClass::RecoverableNoFormat;
    LittleFsMountRecoveryAction action = LittleFsMountRecoveryAction::FailWithoutFormat;
};

/// Returns PacketRF mount-recovery decision for one `lfs_mount()` error.
LittleFsMountRecoveryDecision decide_littlefs_mount_recovery(int mount_rc, bool format_if_mount_fails);

/// Returns short diagnostic name for failure classification.
const char* to_string(LittleFsMountFailureClass value);
/// Returns short diagnostic name for selected recovery action.
const char* to_string(LittleFsMountRecoveryAction value);

}  // namespace prf::config
