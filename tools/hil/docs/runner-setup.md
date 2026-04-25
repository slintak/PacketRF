# Runner Setup

This framework is aimed at Linux workstations and self-hosted runners.

## Required Tools

- Python 3.11+
- `uv`
- `picotool` in `PATH` for current BOOTSEL flashing
- `openocd` in `PATH` when evaluating the SWD path
- serial access permissions (`dialout` / udev rules)
- `iproute2` and `ping` for network checks

## Stable Device Naming

Prefer stable names everywhere:

- control serial: `/dev/serial/by-id/...`
- debug UART: `/dev/serial/by-id/...`
- USB Ethernet: stable host interface name
- W5500 Ethernet: stable host interface name

This is host setup work, not pytest work.

## Runner Permissions

Runner user should be able to:

- open control and debug serial devices
- run `picotool` against USB BOOTSEL devices
- access debug probes through OpenOCD when testing SWD
- configure host interface addresses for ping tests

## Example

Recommended entrypoint from repository root:

```sh
make hil
make hil SCENARIO=full-single-dut
```

By default this expects local uncommitted config in `tools/hil/tests/config/`.
Use the tracked `*.example.yaml` files there as templates.

If you need direct pytest:

```sh
uv sync --project tools/hil --extra dev
uv run --project tools/hil pytest -q \
  tools/hil/tests \
  --scenario-config-dir /etc/packetrf/hil \
  --scenario full-single-dut \
  --hil-artifacts /tmp/hil-artifacts
```

## SWD Notes

- A Raspberry Pi Debug Probe fits the model well because it provides CMSIS-DAP
  for SWD and a separate UART for logs
- multiple probes on one runner are practical if each DUT has the correct
  `flash.debug_probe_serial`
- SWD transport now runs preflight, erase, and program via OpenOCD commands
- for `erase_all` with SWD, set `devices.<dut>.flash_size_mb` explicitly
