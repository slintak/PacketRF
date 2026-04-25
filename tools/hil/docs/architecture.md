# Architecture

`tools/hil` uses a deliberately small layered model:

1. `packetrf_hil.lab_config` loads and validates YAML lab definitions
2. `packetrf_hil.artifacts` manages run-level and test-level artifact paths
3. `packetrf_hil.flash_backend` selects the provisioning backend per DUT
4. `packetrf_hil.picotool` implements the current BOOTSEL flashing path
5. `packetrf_hil.control` wraps `mgmt.MgmtClient` for HIL use
6. `packetrf_hil.device` composes these into a `DeviceHarness`
7. `packetrf_hil.pytest_plugin` provides fixtures and CLI options

## Session Lifecycle

- `provisioned_device`
  - starts session UART capture
  - runs transport preflight
  - runs provisioning through the selected flash backend
  - waits for bootstrap surface
  - validates bootstrap presence from control schema and UART log
- `bootstrapped_device`
  - resolves bootstrap code
  - generates a temporary admin key
  - performs `/crypto/bootstrap/install`
  - waits for owned surface
  - stores device identity artifacts

## Current Test Modules

- `test_flash_bootstrap_surface.py`: fresh-device bootstrap surface
- `test_bootstrap_owned.py`: basic owned-state checks
- `test_control_read_matrix.py`: static read-endpoint coverage on serial and CoAP
- `test_control_security.py`: mutating flow and security negatives
- `test_l3_reachability.py`: host and MikroTik reachability checks (`us0`, `et1`, NPR L3 baseline)
- `test_artifacts_sanity.py`: required artifact presence and non-empty checks
