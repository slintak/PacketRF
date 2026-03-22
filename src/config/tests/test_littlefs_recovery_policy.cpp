#include <catch2/catch_test_macros.hpp>

#include "config/littlefs_recovery_policy.hpp"

TEST_CASE("littlefs.recovery_policy_defaults_to_fail_without_format") {
    const prf::config::LittleFsMountRecoveryDecision decision =
        prf::config::decide_littlefs_mount_recovery(LFS_ERR_CORRUPT, false);

    CHECK(decision.failure_class == prf::config::LittleFsMountFailureClass::UnrecoverableFormatEligible);
    CHECK(decision.action == prf::config::LittleFsMountRecoveryAction::FailWithoutFormat);
}

TEST_CASE("littlefs.recovery_policy_formats_only_explicit_corruption_when_opted_in") {
    const prf::config::LittleFsMountRecoveryDecision decision =
        prf::config::decide_littlefs_mount_recovery(LFS_ERR_CORRUPT, true);

    CHECK(decision.failure_class == prf::config::LittleFsMountFailureClass::UnrecoverableFormatEligible);
    CHECK(decision.action == prf::config::LittleFsMountRecoveryAction::FormatAndRetryMount);
}

TEST_CASE("littlefs.recovery_policy_never_formats_non_corruption_mount_failures") {
    for (const int mount_rc : {LFS_ERR_IO, LFS_ERR_INVAL, LFS_ERR_NOMEM, LFS_ERR_NOSPC}) {
        const prf::config::LittleFsMountRecoveryDecision decision =
            prf::config::decide_littlefs_mount_recovery(mount_rc, true);
        CHECK(decision.failure_class == prf::config::LittleFsMountFailureClass::RecoverableNoFormat);
        CHECK(decision.action == prf::config::LittleFsMountRecoveryAction::FailWithoutFormat);
    }
}

TEST_CASE("littlefs.recovery_policy_success_mount_selects_no_action") {
    const prf::config::LittleFsMountRecoveryDecision decision =
        prf::config::decide_littlefs_mount_recovery(0, true);

    CHECK(decision.failure_class == prf::config::LittleFsMountFailureClass::RecoverableNoFormat);
    CHECK(decision.action == prf::config::LittleFsMountRecoveryAction::None);
}
