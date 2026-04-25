from __future__ import annotations

import pytest

pytestmark = [pytest.mark.hil, pytest.mark.owned, pytest.mark.artifacts, pytest.mark.usefixtures("dut_name")]


def test_required_session_artifacts_exist_and_non_empty(artifact_manager, configured_device, dut_name):
    """Verify mandatory HIL session artifacts exist and are non-empty for post-run diagnostics."""

    assert configured_device is not None
    required = [
        "flash.log",
        "uart-session.log",
        "control.json",
        "pytest-output.log",
    ]
    for name in required:
        if name == "pytest-output.log":
            path = artifact_manager.session_path(name)
        else:
            path = artifact_manager.root / "duts" / dut_name / "session" / name
        assert path.exists(), f"missing required artifact: {path}"
        assert path.stat().st_size > 0, f"artifact is empty: {path}"
