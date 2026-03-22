#include "config/littlefs_recovery_policy.hpp"

namespace prf::config {

LittleFsMountRecoveryDecision decide_littlefs_mount_recovery(const int mount_rc, const bool format_if_mount_fails) {
    if (mount_rc >= 0) {
        return LittleFsMountRecoveryDecision{
            .failure_class = LittleFsMountFailureClass::RecoverableNoFormat,
            .action = LittleFsMountRecoveryAction::None,
        };
    }

    if (mount_rc == LFS_ERR_CORRUPT) {
        return LittleFsMountRecoveryDecision{
            .failure_class = LittleFsMountFailureClass::UnrecoverableFormatEligible,
            .action = format_if_mount_fails ? LittleFsMountRecoveryAction::FormatAndRetryMount
                                            : LittleFsMountRecoveryAction::FailWithoutFormat,
        };
    }

    return LittleFsMountRecoveryDecision{
        .failure_class = LittleFsMountFailureClass::RecoverableNoFormat,
        .action = LittleFsMountRecoveryAction::FailWithoutFormat,
    };
}

const char* to_string(const LittleFsMountFailureClass value) {
    switch (value) {
        case LittleFsMountFailureClass::RecoverableNoFormat:
            return "recoverable_no_format";
        case LittleFsMountFailureClass::UnrecoverableFormatEligible:
            return "unrecoverable_format_eligible";
        default:
            return "unknown";
    }
}

const char* to_string(const LittleFsMountRecoveryAction value) {
    switch (value) {
        case LittleFsMountRecoveryAction::None:
            return "none";
        case LittleFsMountRecoveryAction::FailWithoutFormat:
            return "fail_without_format";
        case LittleFsMountRecoveryAction::FormatAndRetryMount:
            return "format_and_retry_mount";
        default:
            return "unknown";
    }
}

}  // namespace prf::config
