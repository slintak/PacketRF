# Lab Config

The current preferred layout is scenario-driven:

- `devices.yaml`: hardware inventory
- `lab.yaml`: global lab settings (firmware image catalog, artifacts root, optional MikroTik access)
- `scenarios/<name>.yaml`: DUT slot selection + enabled test groups

`make hil` loads this split config via `--scenario-config-dir`.

Repository policy:

- tracked templates are `*.example.yaml`
- local runtime files (`devices.yaml`, `lab.yaml`, `scenarios/*.yaml`)
  stay uncommitted in `tools/hil/tests/config/`

HIL configuration is loaded from YAML.

Example:

```yaml
devices:
  dut1:
    label: pico2-a
    hw_variant: pico2
    serial_number: e6614103e7658b24
    flash:
      transport: picotool
    control:
      transport: serial
      uri: serial:/dev/serial/by-id/usb-PacketRF_Control_A:115200
    debug_uart:
      port: /dev/serial/by-id/usb-FTDI_Debug_A
      baud: 115200
    usb_network:
      host_interface: prf-dut1-usb
      expected_device_ip: 192.168.42.1
      expected_host_ip: 192.168.42.2
      manage_host_ip: true
    w5500_network:
      expected_device_ip: 192.168.40.31
      manage_host_ip: false
    capabilities:
      usb_eth: true
      w5500: true
      npr: false

firmware:
  default_image: /absolute/path/to/packetrf_fw.elf
  erase_mode: range
  flash_size_mb: 4
  lfs_partition_size_bytes: 131072

artifacts:
  root: /tmp/hil-artifacts

timeouts:
  boot_s: 20
  request_s: 4
  reboot_s: 20
```

## `devices.*`

- `serial_number`: DUT identity used in logs and defaults
- `flash.transport`: `picotool` or `swd`
- `control.uri`: management transport endpoint
- `debug_uart`: dedicated log UART
- `usb_network` / `w5500_network`:
  - `host_interface` (optional; used for `ping -I`)
  - `expected_device_ip`
  - `expected_host_ip` (optional)
  - `manage_host_ip` (`true` by default; when `false`, HIL does not run `ip link/ip addr`)
- `capabilities`: expected hardware features exposed to tests

## `flash`

### `picotool`

Current working provisioning backend for BOOTSEL flashing over USB.

### `swd`

OpenOCD-based provisioning path for SWD debug probes.

Recommended RP2350 setup keys under `devices.<dut>.flash`:

- `transport: swd`
- `debug_probe_serial`
- `openocd_bin` (optional, defaults to `openocd`)
- `openocd_scripts_dir` (optional, required when system scripts lack RP2350 target)
- `openocd_interface` (for example `interface/cmsis-dap.cfg`)
- `openocd_target` (for example `target/rp2350.cfg`)
- `openocd_speed_khz`

Notes:

- For SWD `erase_all`, define `devices.<dut>.flash_size_mb`.
- If your distro OpenOCD has no `rp2350.cfg`, point `openocd_bin` and
  `openocd_scripts_dir` to a build that provides RP2350 scripts.

## `firmware`

- `default_image`: firmware image used when `--fw-image` is not provided
- `erase_mode`:
  - `all`
  - `range`
  - `none`
- `flash_size_mb`: total flash size used for computed end-of-flash erase range
- `lfs_partition_size_bytes`: LittleFS partition size at end of flash (default `131072`)
- `erase_range_start` + `erase_range_end`: explicit alternative for `range`

With `erase_mode: range` and no explicit start/end, HIL erases only LittleFS
partition region (`flash_end - lfs_partition_size_bytes .. flash_end`) instead
of whole flash.

## `usb_network` Defaults

The example `192.168.42.1` reflects the PacketRF factory default local service
pool (`pool2`) used by `us0` in `from-pool` mode.

## Practical Rules

- always use stable `/dev/serial/by-id/...` paths
- keep host network interface naming stable outside pytest
- prepare the lab so tests can run unattended
- prefer one debug probe per DUT when moving toward SWD provisioning

## Host Network Stability

For reliable `coap_usb` and `us0` ping tests, the host side of USB-Ethernet must
be deterministic during the whole run.

- Recommended on CI/runner: run HIL with privileges and use
  `usb_network.manage_host_ip: true`.
- If host network manager (NetworkManager/systemd-networkd) also manages the
  same interface, address can flap during USB re-enumeration after DUT reboot.
- When the interface loses IPv4 temporarily, Linux may choose unrelated source
  (for example `172.x.x.x`) and CoAP/ping fail or are skipped by guard checks.

If you keep `manage_host_ip: false`, ensure host DHCP/static policy is stable
and does not race with test execution.
