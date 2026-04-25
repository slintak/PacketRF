# PacketRF HIL Framework

`tools/hil` is the Python hardware-in-the-loop framework for PacketRF firmware
running on real hardware.

Its purpose is to automate repeatable checks that are impossible to prove with
host-only tests alone:

- fresh-device bootstrap process
- owned-device control behavior
- serial and CoAP parity
- basic network reachability on real interfaces
- artifact capture from provisioning, UART, and control traffic

## Current Status

This framework is useful already, but it is still work in progress.
It is not yet the final reliable unattended HIL system we want.

Important reality today:

- the BOOTSEL / `picotool` path is convenient and works often enough for manual
  development
- it is not yet reliable enough for the kind of unattended, repeatable HIL
  flashing we ultimately want
- long-term HIL stability requires SWD programming
- SWD backend now executes preflight, erase, and program via OpenOCD.

So the framework should still be treated as an engineering tool under active
development, not as a finished test environment.

## What Is Implemented

- YAML lab config parser (`packetrf_hil.lab_config`)
- artifact manager (`packetrf_hil.artifacts`)
- flash backend abstraction (`packetrf_hil.flash_backend`)
- BOOTSEL flashing through `picotool`
- session UART capture
- `MgmtClient` wrapper with transcript logging and reconnect retry
- pytest plugin and fixture lifecycle
- test suite covering bootstrap, owned state, control read matrix, security
  negatives, and basic network checks

## Why HIL Exists Next To Host Tests

Host-side unit tests protect protocol logic, parsers, config handling, and a
large part of the runtime APIs. HIL exists for the parts possible to test only
on the real hardware:

- flashing and first boot
- USB enumeration and local service interfaces
- serial transport behavior on a real device
- end-to-end control surface availability
- physical interface reachability

The goal is not to replace host tests. The goal is to add targeted hardware
proof where host tests cannot help.

## Session Lifecycle

Each HIL run uses explicit phases:

1. `provisioned_device`
   - erase + flash once per session
   - wait for bootstrap surface
   - validate bootstrap visibility from UART logs

2. `bootstrapped_device`
   - read bootstrap code from UART log or CLI override
   - generate a temporary admin key
   - perform `/crypto/bootstrap/install`
   - verify owned-state surface

## Quick Start

From the repository root:

```sh
make hil
```

Run one scenario only:

```sh
make hil SCENARIO=full-single-dut
```

Initial local setup from tracked templates:

```sh
cp tools/hil/tests/config/devices.example.yaml tools/hil/tests/config/devices.yaml
cp tools/hil/tests/config/lab.example.yaml tools/hil/tests/config/lab.yaml
cp tools/hil/tests/config/scenarios/full-single-dut.example.yaml tools/hil/tests/config/scenarios/full-single-dut.yaml
```

`make hil` uses `tools/hil/tests/config` by default and expects local
non-committed runtime YAML there (`devices.yaml`, `lab.yaml`,
`scenarios/*.yaml`).

Tracked templates are committed as `*.example.yaml`.

Direct pytest invocation is still available:

```sh
uv sync --project tools/hil --extra dev
uv run --project tools/hil pytest tools/hil/tests \
  --scenario-config-dir tools/hil/tests/config \
  --scenario full-single-dut
```

Useful flags:

- `--scenario-config-dir /path/to/config`
- `--scenario full-single-dut`
- `--fw-image /path/to/fw.elf`
- `--erase-mode all|range|none`
- `--bootstrap-code 0011`
- `--hil-artifacts /tmp/hil-artifacts`
- `--no-final-bootsel`

For `erase_mode=range`, HIL now defaults to erasing only LittleFS config
partition at end of flash (based on `flash_size_mb` and
`lfs_partition_size_bytes`) instead of wiping whole flash.

## Flash Transports

Per DUT, the lab YAML chooses one provisioning path:

- `flash.transport: picotool` for BOOTSEL flashing over USB
- `flash.transport: swd` for Debug Probe / OpenOCD based provisioning

Current state:

- `picotool` backend performs BOOTSEL erase/program/load
- `swd` backend performs preflight, erase, and program via OpenOCD
- the reason this matters is practical: unattended HIL flashing over USB
  BOOTSEL has not been reliable enough yet, so SWD is the necessary next step

## Documentation

- [Architecture](docs/architecture.md)
- [Lab Config](docs/lab-config.md)
- [Runner Setup](docs/runner-setup.md)
- [Writing Tests](docs/writing-tests.md)
- [Artifacts](docs/artifacts.md)
