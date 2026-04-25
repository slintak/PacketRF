# Writing Tests

Use fixtures. Do not embed provisioning logic directly in tests.

## Fixture Intent

- `provisioned_device`: freshly flashed, unowned device in bootstrap-visible state
- `bootstrapped_device`: owned device after automatic bootstrap
- `artifact_manager`: artifact paths for logs and transcripts

## State Markers

Use marker and fixture consistently:

- `pytest.mark.bootstrap` with `provisioned_device`
- `pytest.mark.owned` with `bootstrapped_device`

The plugin sorts bootstrap-marked tests first, but the real state guarantee must
come from fixture usage.

## Coverage Strategy

HIL should focus on hardware truths, not duplicate all host unit tests.
Use it for things such as:

- bootstrap visibility on a real device
- serial versus CoAP parity on hardware
- signed control behavior against a real runtime
- interface-level reachability on `us0` or `et1`

Avoid turning HIL into a giant slow replacement for unit tests.

## Example

```python
import pytest

pytestmark = [pytest.mark.hil, pytest.mark.owned]


def test_system_status(bootstrapped_device):
    response = bootstrapped_device.control.command("/system/status")
    response.expect_ok()
```

## Rules

- do not call `picotool` directly from tests
- use session UART artifacts instead of opening ad-hoc UART readers
- keep hardware orchestration in fixtures and helpers
- keep tests scenario-focused and deterministic
- add a short docstring explaining what each test verifies

## Mutating Tests

Preferred flow:

1. read baseline state
2. apply the smallest deterministic change
3. reread and validate typed fields
4. reboot and recheck persistence only where it matters

Be conservative. HIL tests should not destabilize the shared lab unless the test
is specifically about recovery or reprovisioning.
